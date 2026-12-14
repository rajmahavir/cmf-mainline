// SPDX-License-Identifier: GPL-2.0
/*
 * MT6878 (CMF Phone 1) native display: translated scanout and the
 * display-VA firmware step after DISP power-on (Stage 86).
 *
 * Built from the v2 boot module verified on hardware (Stages 51-52, 86 trial):
 *   attach (once, after the native CRTC's first enable): identity table for the
 *   native scanout pool, SECURE_BANK_INIT, CMDQ_ENABLE_DISP_VA, bank 0 under
 *   GenieZone Type 2 (PT_BASE written once), larb0 port 2 MMU_EN, fault watch.
 *   reapply (after every real DISP power-on): CMDQ_ENABLE_DISP_VA and port 2
 *   MMU_EN, as the vendor driver does on every CRTC enable. The firmware
 *   program re-opens the MMSYS crossbar (security 0xa00-0xa08) that a DISP
 *   power cycle locks, and makes larb ports secure, which needs translation.
 */
#include "am23-owner.h"
#include <linux/arm-smccc.h>
#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/io-pgtable.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/irqflags.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/sched/task.h>
#include <linux/sizes.h>
#include <linux/workqueue.h>
#include <linux/soc/mediatek/mt6878-disp-iommu.h>

#define MMINFRA_CFG_BASE	0x1e800000
#define MMINFRA_CG0_STA		0x100
#define  CG_GCE_D		BIT(0)

#define BANK0_BASE		0x1e802000
#define REG_PT_BASE		0x000
#define REG_INVALIDATE		0x020
#define  F_INV_RANGE		BIT(0)
#define  F_ALL_INVLD		BIT(1)
#define REG_INV_SEL		0x02c
#define  F_INVLD_EN		(BIT(0) | BIT(1))
#define REG_CTRL		0x110
#define  F_SYNC_INVLDT_EN	BIT(3)
#define REG_CPE_DONE		0x12c
#define REG_FAULT_ST0		0x130
#define REG_FAULT_ST1		0x134
#define REG_MMU0_FAULT_VA	0x13c
#define REG_MMU0_INT_ID		0x150
#define L2_FAULTS		(BIT(0) | BIT(1) | BIT(5) | BIT(6))
#define MAIN_FAULTS		(GENMASK(5, 0) | GENMASK(12, 7))
#define FW_PT_BASE		0xc0000007

#define LARB0_BASE		0x1401e000
#define LARB_NONSEC_CON(p)	(0x380 + (p) * 4)
#define  F_MMU_EN		BIT(0)
#define RDMA0_PORT		2

#define OVL0_BASE		0x14002000
#define OVL_L0_PITCH		0x044
#define OVL_L0_ADDR		0xf40

#define GCED_BASE		0x1e980000
#define GCE_SYNC_TOKEN_ID	0x60
#define GCE_SYNC_TOKEN_VAL	0x64
#define GCE_SYNC_TOKEN_UPD	0x68
#define  TOKEN_UPD_SET		BIT(16)
#define T29_ENABLE		(0x100 + 29 * 0x80 + 0x04)
#define TOKEN_START		0x2b4
#define TOKEN_END		0x2b5

#define MTK_IOMMU_SECURE_CONTROL	0xC2000514
#define SECBANK_INIT_DISP		0x400
#define MTK_SIP_CMDQ_CONTROL		0xC2000518
#define CMDQ_ENABLE_DISP_VA		1
#define HYP_TYPE2_EN		0xBB00FFA4
#define HYP_REG_REGION		0xBB00FFA5
#define HYP_IOVA_TO_PHYS	0xBB00FFA6
#define HYP_TYPE2_INV		0xBB00FFA7
#define HYP_TABLE		0
#define TLB_ADDR(a)		((lower_32_bits(a) & GENMASK(31, 12)) | upper_32_bits(a))

/* mblock-15-framebuffer in the live DT. */
static unsigned long pool_base = 0xf5000000;	/* native-scanout pool */
module_param(pool_base, ulong, 0400);
static unsigned long pool_size = 0x04000000;
module_param(pool_size, ulong, 0400);
static int watch_ms = 2000;
module_param(watch_ms, int, 0400);
static int dry_run;
module_param(dry_run, int, 0400);
MODULE_PARM_DESC(dry_run, "1: phase A only, change nothing");

static const struct {
	u64 base, size;
} regions[] = {
	{ 0x108000000ULL, SZ_64M },		/* CCU0 */
	{ 0x10c000000ULL, SZ_64M },		/* CCU1 */
	{ 0x110000000ULL, 0x60000000ULL },	/* VDO_UP */
};

static void __iomem *cfg, *bank, *larb, *ovl, *gce;
static struct io_pgtable_ops *ops;
static bool attached;			/* set once RDMA0 is translated (PASS) */

static unsigned long smc(unsigned long id, unsigned long a1, unsigned long a2,
			 unsigned long a3)
{
	struct arm_smccc_res res;

	arm_smccc_smc(id, a1, a2, a3, 0, 0, 0, 0, &res);
	return res.a0;
}

static void snapshot(const char *when)
{
	pr_info("cmf-dispiommu: %s pt=%#x ctrl=%#x st0=%#x st1=%#x va=%#x id=%#x port2=%#x ovl=%#x\n",
		when, readl(bank + REG_PT_BASE), readl(bank + REG_CTRL),
		readl(bank + REG_FAULT_ST0), readl(bank + REG_FAULT_ST1),
		readl(bank + REG_MMU0_FAULT_VA), readl(bank + REG_MMU0_INT_ID),
		readl(larb + LARB_NONSEC_CON(RDMA0_PORT)), readl(ovl + OVL_L0_ADDR));
}

enum bank_fault_kind {
	BANK_FAULT_NONE,
	BANK_FAULT_CAMERA,
	BANK_FAULT_DISPLAY,
	BANK_FAULT_UNKNOWN,
	BANK_FAULT_MIXED,
};

#define REG_INT_CONTROL0	0x120
#define REG_INT_MAIN		0x124
#define REG_MMU1_FAULT_VA	0x144
#define REG_MMU1_INT_ID		0x154
#define F_INT_CLEAR		BIT(12)
#define F_INV_DONE		BIT(4)
#define F_TF0			BIT(0)
#define F_TF1			BIT(7)
#define F_TF			(F_TF0 | F_TF1)
#define FAULT_MASTER_MASK	GENMASK(12, 2)
#define CAMSV_E_WDMA		0x1998
#define CAMSV_E_CQI		0x1988
/* NothingOSS MT6878 iommu_port.h: tf_larb 0x30, ports 0 through 16. */
#define RAWA_FAULT_LARB		(0x30 << 7)
#define RAWA_FAULT_LAST		(RAWA_FAULT_LARB | (16 << 2))
/* NothingOSS MT6878 iommu_port.h: LARB17 (YUV A) tf_larb 0x3e, ports 0 through 7. */
#define YUVA_FAULT_LARB		(0x3e << 7)
#define YUVA_FAULT_LAST		(YUVA_FAULT_LARB | (7 << 2))

struct bank_fault {
	u32 st0, st1;
	u32 va[2], id[2];
	bool unstable;
};

static DEFINE_SPINLOCK(fault_lock);
static bool camera_blocked;
static bool fault_irq_enabled;
static int fault_irq;
static struct device *bank_dev;
static u32 live_ttbr;

static bool fault_master_is_rawa(u32 id)
{
	u32 master = id & FAULT_MASTER_MASK;

	return (master >= RAWA_FAULT_LARB && master <= RAWA_FAULT_LAST) ||
	       (master >= YUVA_FAULT_LARB && master <= YUVA_FAULT_LAST);
}

static enum bank_fault_kind fault_master(u32 id)
{
	u32 master = id & FAULT_MASTER_MASK;

	if (master == CAMSV_E_WDMA || master == CAMSV_E_CQI || fault_master_is_rawa(id))
		return BANK_FAULT_CAMERA;

	/* MT6878 MM port table: display LARBs 0/1 and LARB2 display fake. */
	if (master <= (6 << 2) ||
	    (master >= (0x8 << 7) && master <= ((0x8 << 7) | (5 << 2))) ||
	    master == ((0x12 << 7) | (4 << 2)))
		return BANK_FAULT_DISPLAY;

	return BANK_FAULT_UNKNOWN;
}

static enum bank_fault_kind classify_fault(const struct bank_fault *f)
{
	enum bank_fault_kind result = BANK_FAULT_NONE;
	unsigned int i;

	if (f->unstable)
		return BANK_FAULT_UNKNOWN;
	if ((f->st0 & ~F_INV_DONE) || (f->st1 & ~F_TF))
		result = BANK_FAULT_UNKNOWN;

	for (i = 0; i < 2; i++) {
		enum bank_fault_kind master;

		if (!(f->st1 & (i ? F_TF1 : F_TF0)))
			continue;

		master = fault_master(f->id[i]);
		if (result != BANK_FAULT_NONE && result != master)
			return BANK_FAULT_MIXED;
		result = master;
	}

	return result;
}

static bool attach_fault_fallback(const struct bank_fault *f,
				  enum bank_fault_kind kind)
{
	/* A report containing RAW A or YUV A cannot send display to bypass, even when mixed. */
	if (((f->st1 & F_TF0) && fault_master_is_rawa(f->id[0])) ||
	    ((f->st1 & F_TF1) && fault_master_is_rawa(f->id[1])))
		return false;

	/* Preserve the legacy display watch's masks and port fallback. */
	return kind != BANK_FAULT_CAMERA &&
	       ((f->st0 & L2_FAULTS) || (f->st1 & MAIN_FAULTS));
}

static struct bank_fault read_fault(void)
{
	struct bank_fault f = {
		.st0 = readl(bank + REG_FAULT_ST0),
		.st1 = readl(bank + REG_FAULT_ST1),
	};

	if (f.st1 & F_TF0) {
		f.va[0] = readl(bank + REG_MMU0_FAULT_VA);
		f.id[0] = readl(bank + REG_MMU0_INT_ID);
	}
	if (f.st1 & F_TF1) {
		f.va[1] = readl(bank + REG_MMU1_FAULT_VA);
		f.id[1] = readl(bank + REG_MMU1_INT_ID);
	}

	f.unstable = ((f.st0 ^ readl(bank + REG_FAULT_ST0)) & ~F_INV_DONE) ||
		     f.st1 != readl(bank + REG_FAULT_ST1);
	return f;
}

static void report_bank_fault(const struct bank_fault *f,
			      enum bank_fault_kind kind)
{
	unsigned int i;

	pr_warn_ratelimited("cmf-dispiommu: bank0 class=%d st=%#x/%#x unstable=%u\n",
			    kind, f->st0, f->st1, f->unstable);
	for (i = 0; i < 2; i++) {
		u32 va = f->va[i];
		u64 iova = ((u64)FIELD_GET(GENMASK(11, 9), va) << 32) |
			   (va & GENMASK(31, 12));

		if (!(f->st1 & (i ? F_TF1 : F_TF0)))
			continue;
		pr_warn_ratelimited("cmf-dispiommu: mmu%u master=%#x raw=%#x iova=%#llx %s\n",
				    i, (u32)(f->id[i] & FAULT_MASTER_MASK),
				    f->id[i], iova, (va & BIT(1)) ? "write" : "read");
	}
}

/* Boot attach has exclusive ownership of the table and no camera lease. */
static bool attach_fault(void)
{
	struct bank_fault f = read_fault();
	enum bank_fault_kind kind = classify_fault(&f);
	unsigned long flags;

	if (kind == BANK_FAULT_NONE)
		return false;

	spin_lock_irqsave(&fault_lock, flags);
	if (!camera_blocked)
		report_bank_fault(&f, kind);
	camera_blocked = true;
	spin_unlock_irqrestore(&fault_lock, flags);

	return attach_fault_fallback(&f, kind);
}

static u32 token(u16 id)
{
	unsigned long flags;
	u32 saved, val;

	local_irq_save(flags);
	saved = readl(gce + GCE_SYNC_TOKEN_ID);
	writel(id, gce + GCE_SYNC_TOKEN_ID);
	val = readl(gce + GCE_SYNC_TOKEN_VAL);
	writel(saved, gce + GCE_SYNC_TOKEN_ID);
	local_irq_restore(flags);
	return val;
}

/* Microseconds until 0x2b5 is set, or -1 after ms. */
static s64 wait_end(int ms)
{
	ktime_t t0 = ktime_get();

	do {
		if (token(TOKEN_END))
			return ktime_us_delta(ktime_get(), t0);
		udelay(50);
	} while (ktime_ms_delta(ktime_get(), t0) < ms);
	return -1;
}

static int invalidate(void)
{
	u32 done;
	int ret;

	writel(0, bank + REG_CPE_DONE);
	if (readl(bank + REG_CPE_DONE))
		return -EIO;
	writel(F_INVLD_EN, bank + REG_INV_SEL);
	writel(F_ALL_INVLD, bank + REG_INVALIDATE);
	ret = readl_poll_timeout_atomic(bank + REG_CPE_DONE, done, done, 10, 1000);
	if (ret)
		return ret;
	writel(0, bank + REG_CPE_DONE);
	return readl(bank + REG_CPE_DONE) ? -EIO : 0;
}

static int sync_range(unsigned long iova, size_t size)
{
	unsigned long r = smc(HYP_TYPE2_INV, TLB_ADDR(iova), TLB_ADDR(iova + size - 1), HYP_TABLE);

	return r ? -EIO : invalidate();
}

static u64 ns_lookup(unsigned long iova)
{
	unsigned long a0 = smc(HYP_IOVA_TO_PHYS, lower_32_bits((u64)iova),
			       upper_32_bits((u64)iova), HYP_TABLE);
	u32 ns = a0 & 0xffffffff;

	return ((u64)FIELD_GET(GENMASK(2, 0), ns) << 32) | (ns & GENMASK(31, 12));
}

static void set_port(bool translated)
{
	u32 v = readl(larb + LARB_NONSEC_CON(RDMA0_PORT));

	writel(translated ? v | F_MMU_EN : v & ~F_MMU_EN, larb + LARB_NONSEC_CON(RDMA0_PORT));
}

static int map_identity(unsigned long iova, phys_addr_t pa, size_t size)
{
	size_t mapped, off;
	int ret;

	for (off = 0; off < size; off += SZ_4K) {
		mapped = 0;
		ret = ops->map_pages(ops, iova + off, pa + off, SZ_4K, 1,
				     IOMMU_READ | IOMMU_WRITE, GFP_KERNEL, &mapped);
		if (ret || mapped != SZ_4K)
			return ret ? ret : -EIO;
	}
	return 0;
}

#define CAMERA_WINDOW_START	0x30000000UL
#define CAMERA_WINDOW_END	0x31000000UL
#define CAMERA_OFFSET		SZ_64K
#define CAMERA_IOVA		(CAMERA_WINDOW_START + CAMERA_OFFSET)
#define CAMERA_MAX_SIZE		(4608U * 1296U)
#define CAMERA_GUARD_SIZE	(2 * SZ_4K)
#define CAMERA_POOL_START	0x60000000ULL
#define CAMERA_POOL_SIZE	SZ_8M
#define CAMERA_SLOT_BYTES	0x390000UL
#define CAMERA_SLOT_B_IOVA	(CAMERA_WINDOW_START + 0x3a2000UL)
#define CAMERA_SLOT_B_PHYS	(CAMERA_POOL_START + 0x3a2000ULL)
#define CAMERA_PAIR_SPAN		(CAMERA_SLOT_B_IOVA + CAMERA_SLOT_BYTES - CAMERA_IOVA)
#define CAMERA_CENTRAL_BASE	0x1a104000
#define RAWA_OUTER_BASE		0x1a030000
#define RAWA_INNER_BASE		0x1a038000
#define RAWA_LARB_BASE		0x1a026000
#define RAWA_IMGO_PORT		5
#define RAWA_BANK_SEL		GENMASK(15, 8)
#define RAWA_PATH_SEL		GENMASK(19, 16)
#define RAWA_PORT_OSTD		(0x280 + 4 * RAWA_IMGO_PORT)
#define RAWA_PORT_INT_OSTD	(0x780 + 4 * RAWA_IMGO_PORT)
#define YUVA_LARB_BASE		0x1a027000
#define YUVA_YUVO_PORT		0
#define LARB_PORT_OSTD(p)	(0x280 + 4 * (p))
#define LARB_PORT_INT_OSTD(p)	(0x780 + 4 * (p))

/* One translated writer port per RAW A lease: IMGO on LARB16 or YUVO on LARB17. */
struct rawa_port_desc {
	phys_addr_t base;
	u32 larb_id;
	unsigned int index;
	const char *phandle;
	const char *region;
};

static const struct rawa_port_desc rawa_imgo = {
	RAWA_LARB_BASE, 16, RAWA_IMGO_PORT, "mediatek,larb", "cmf-rawa-imgo",
};
static const struct rawa_port_desc rawa_yuvo = {
	YUVA_LARB_BASE, 17, YUVA_YUVO_PORT, "mediatek,yuv-larb", "cmf-rawa-yuvo",
};

/* Am23: CQI_R1 is LARB16 port 0; a separate read-only extent shares the
 * existing exclusive RAWA cookie and fault lifetime with the YUVO writer. */
#define RAWA_CQ_BYTES SZ_16K
static const struct rawa_port_desc rawa_cqi = {
 RAWA_LARB_BASE, 16, 0, "mediatek,larb", "cmf-rawa-cqi",
};
static const struct rawa_port_desc rawa_yuvo_cq = {
 YUVA_LARB_BASE, 17, YUVA_YUVO_PORT, "mediatek,yuv-larb", "cmf-rawa-yuvo-cq",
};

/* Am33: the RAW A statistics writers (FLKO, TSFSO, AAO, AAHO, LTMSO, LTMSHO,
 * FHO) share LARB16 ports. One write-only extent follows the CQ extent and its
 * guard. Every LARB16 port except CQI (and the reserved 13) is translated for
 * the lease, so traffic from any unexpected port faults on an unmapped IOVA
 * instead of reaching physical memory. */
#define RAWA_STATS_IOVA		(CAMERA_SLOT_B_IOVA + RAWA_CQ_BYTES + CAMERA_GUARD_SIZE)
#define RAWA_STATS_PHYS		(CAMERA_SLOT_B_PHYS + RAWA_CQ_BYTES + CAMERA_GUARD_SIZE)
#define RAWA_STATS_BYTES	SZ_4M
#define RAWA_STATS_SPAN		(RAWA_STATS_IOVA + RAWA_STATS_BYTES - CAMERA_IOVA)
#define RAWA_STATS_PORTS	(GENMASK(15, 1) & ~BIT(13))
static_assert(RAWA_STATS_PHYS + RAWA_STATS_BYTES <= CAMERA_POOL_START + CAMERA_POOL_SIZE);
static_assert(RAWA_STATS_IOVA + RAWA_STATS_BYTES + CAMERA_GUARD_SIZE <= CAMERA_WINDOW_END);
static const struct rawa_port_desc rawa_yuvo_stats = {
 YUVA_LARB_BASE, 17, YUVA_YUVO_PORT, "mediatek,yuv-larb", "cmf-rawa-yuvo-stats",
};
struct camera_lease {
	struct device *dev;
	struct module *owner;
	void (*stop)(void *data);
	void *data;
	u64 cookie;
	size_t bytes;
	bool paired, cq;
 void __iomem *cqi_larb;
 u32 cqi_saved;
 bool cqi_written;
 bool stats;
 u32 stats_saved[16];
 u16 stats_written;
	u32 int_control0, int_main;
	bool armed;
	bool releasing;
	void __iomem *rawa_larb;
	const struct rawa_port_desc *rawa_port;
	u32 rawa_port_saved;
	bool rawa_port_written;
};

static DEFINE_MUTEX(state_lock);
static struct camera_lease camera;
static u64 next_cookie;
static bool window_checked, quarantined;

/*
 * A broker fd owns exclusion for the lifetime of the service. A hardware
 * lease must be marked pending before preparation and marked clean only
 * after postflight. Closing a pending fd latches exclusion until reboot.
 */
enum camera_exclusion_owner {
	CAMERA_EXCLUSION_IDLE,
	CAMERA_EXCLUSION_BROKER,
	CAMERA_EXCLUSION_BROKER_PENDING,
	CAMERA_EXCLUSION_BROKER_RETAINED,
	CAMERA_EXCLUSION_RAWA,
};

#define CAMERA_EXCLUSION_PENDING	_IO('C', 0)
#define CAMERA_EXCLUSION_CLEAN		_IO('C', 1)

static enum camera_exclusion_owner camera_exclusion;
static bool camera_exclusion_ready;
static struct task_struct *rawa_claimant;

static int camera_exclusion_open(struct inode *inode, struct file *file)
{
	int ret = 0;

	mutex_lock(&state_lock);
	if (camera_exclusion == CAMERA_EXCLUSION_IDLE)
		camera_exclusion = CAMERA_EXCLUSION_BROKER;
	else
		ret = -EBUSY;
	mutex_unlock(&state_lock);

	return ret;
}

static long camera_exclusion_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int ret = 0;

	mutex_lock(&state_lock);
	switch (cmd) {
	case CAMERA_EXCLUSION_PENDING:
		if (camera_exclusion == CAMERA_EXCLUSION_BROKER)
			camera_exclusion = CAMERA_EXCLUSION_BROKER_PENDING;
		else
			ret = -EBUSY;
		break;
	case CAMERA_EXCLUSION_CLEAN:
		if (camera_exclusion == CAMERA_EXCLUSION_BROKER_PENDING)
			camera_exclusion = CAMERA_EXCLUSION_BROKER;
		else
			ret = -EINVAL;
		break;
	default:
		ret = -ENOTTY;
		break;
	}
	mutex_unlock(&state_lock);

	return ret;
}

static int camera_exclusion_release(struct inode *inode, struct file *file)
{
	mutex_lock(&state_lock);
	if (camera_exclusion == CAMERA_EXCLUSION_BROKER_PENDING)
		camera_exclusion = CAMERA_EXCLUSION_BROKER_RETAINED;
	else if (camera_exclusion == CAMERA_EXCLUSION_BROKER)
		camera_exclusion = CAMERA_EXCLUSION_IDLE;
	mutex_unlock(&state_lock);

	return 0;
}

static const struct file_operations camera_exclusion_fops = {
	.owner = THIS_MODULE,
	.open = camera_exclusion_open,
	.unlocked_ioctl = camera_exclusion_ioctl,
	.compat_ioctl = camera_exclusion_ioctl,
	.release = camera_exclusion_release,
};

static struct miscdevice camera_exclusion_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "cmf-camera-exclusion",
	.fops = &camera_exclusion_fops,
	.mode = 0600,
};

static int __init camera_exclusion_init(void)
{
	int ret = misc_register(&camera_exclusion_dev);

	mutex_lock(&state_lock);
	camera_exclusion_ready = !ret;
	mutex_unlock(&state_lock);

	return ret;
}
device_initcall(camera_exclusion_init);

int mt6878_camera_rawa_acquire(void)
{
	int ret = 0;

	mutex_lock(&state_lock);
	if (!camera_exclusion_ready)
		ret = -ENODEV;
	else if (camera_exclusion != CAMERA_EXCLUSION_IDLE ||
		 camera.dev || quarantined || READ_ONCE(camera_blocked))
		ret = -EBUSY;
	else {
		camera_exclusion = CAMERA_EXCLUSION_RAWA;
		get_task_struct(current);
		rawa_claimant = current;
	}
	mutex_unlock(&state_lock);

	return ret;
}
EXPORT_SYMBOL_GPL(mt6878_camera_rawa_acquire);

void mt6878_camera_rawa_release(void)
{
	struct task_struct *claimant = NULL;

	mutex_lock(&state_lock);
	if (camera_exclusion == CAMERA_EXCLUSION_RAWA && rawa_claimant == current &&
	    !camera.dev && !quarantined) {
		claimant = rawa_claimant;
		rawa_claimant = NULL;
		camera_exclusion = CAMERA_EXCLUSION_IDLE;
	}
	mutex_unlock(&state_lock);
	if (claimant)
		put_task_struct(claimant);
}
EXPORT_SYMBOL_GPL(mt6878_camera_rawa_release);

static void camera_stop_work(struct work_struct *work)
{
	/* The lease stays pinned until the IRQ and this work are synchronized. */
	camera.stop(camera.data);
}

static DECLARE_WORK(camera_stop, camera_stop_work);

/* Preserve bank latches. The dedicated GIC line stays masked after a fault. */
static void mask_bank_irq(void)
{
	lockdep_assert_held(&fault_lock);
	if (!fault_irq_enabled)
		return;

	fault_irq_enabled = false;
	disable_irq_nosync(fault_irq);
}

static void latch_runtime_fault(const struct bank_fault *f,
				enum bank_fault_kind kind)
{
	lockdep_assert_held(&fault_lock);
	if (kind == BANK_FAULT_NONE || camera_blocked)
		return;

	camera_blocked = true;
	mask_bank_irq();
	report_bank_fault(f, kind);
	if (camera.dev && !camera.releasing &&
	    (kind == BANK_FAULT_CAMERA || camera.armed))
		schedule_work(&camera_stop);
}

static irqreturn_t bank_irq_handler(int irq, void *data)
{
	unsigned long flags;
	struct bank_fault f;
	enum bank_fault_kind kind;

	spin_lock_irqsave(&fault_lock, flags);
	f = read_fault();
	kind = classify_fault(&f);
	if (kind == BANK_FAULT_NONE) {
		/* Dedicated level IRQ, but no trustworthy bank report. */
		f.unstable = true;
		kind = BANK_FAULT_UNKNOWN;
	}
	latch_runtime_fault(&f, kind);
	spin_unlock_irqrestore(&fault_lock, flags);

	return IRQ_HANDLED;
}

static int bank_probe(struct platform_device *pdev)
{
	struct resource *res;
	int irq, ret;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || res->start != BANK0_BASE || resource_size(res) != SZ_4K)
		return -EINVAL;

	if (!pdev->dev.pm_domain)
		return -EPROBE_DEFER;

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	ret = devm_request_irq(&pdev->dev, irq, bank_irq_handler, IRQF_NO_AUTOEN,
			       dev_name(&pdev->dev), &pdev->dev);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "bank 0 IRQ unavailable\n");

	pm_runtime_enable(&pdev->dev);
	mutex_lock(&state_lock);
	fault_irq = irq;
	WRITE_ONCE(bank_dev, &pdev->dev);
	mutex_unlock(&state_lock);

	return 0;
}

static const struct of_device_id bank_of_match[] = {
	{ .compatible = "nothing,cmf-mt6878-disp-iommu-bank0" },
	{ }
};

static struct platform_driver bank_driver = {
	.probe = bank_probe,
	.driver = {
		.name = "cmf-mt6878-disp-iommu-bank0",
		.of_match_table = bank_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(bank_driver);

static bool bank_live(void)
{
	return live_ttbr && readl(bank + REG_PT_BASE) == live_ttbr &&
	       (readl(bank + REG_CTRL) & F_SYNC_INVLDT_EN);
}

static bool page_matches(unsigned long iova, phys_addr_t pa)
{
	unsigned long raw;

	if (ops->iova_to_phys(ops, iova) != pa)
		return false;

	raw = smc(HYP_IOVA_TO_PHYS, lower_32_bits(iova), upper_32_bits(iova),
		  HYP_TABLE);
	if (!pa)
		return raw == 0;

	/* Type 2, 4 KiB leaf. The NS result is in the low word. */
	return FIELD_GET(GENMASK(11, 8), raw) == 0xa &&
	       (((u64)(raw & GENMASK(2, 0)) << 32) |
		(raw & GENMASK(31, 12))) == pa && !(raw >> 32);
}

static bool extent_matches(unsigned long iova, phys_addr_t pa, size_t bytes)
{
	size_t offset;

	for (offset = 0; offset < bytes; offset += SZ_4K)
		if (!page_matches(iova + offset, pa ? pa + offset : 0))
			return false;

	return true;
}

static int camera_sync(size_t bytes)
{
	if (!bank_live())
		return -EIO;

	/* The coherent ARM_V7S PTE stores precede the GZ mirror update. */
	wmb();
	return sync_range(CAMERA_IOVA, bytes);
}

static bool remove_camera_range(unsigned long iova, size_t bytes)
{
	struct iommu_iotlb_gather gather = { .queued = true };
	size_t offset;
	bool short_unmap = false;

	/* Remove only leaf PTEs. ARM_V7S keeps these walk tables allocated. */
	for (offset = 0; offset < bytes; offset += SZ_4K) {
		if (ops->unmap_pages(ops, iova + offset, SZ_4K, 1, &gather) != SZ_4K)
			short_unmap = true;
	}
	return short_unmap;
}

static int remove_camera_pages(size_t bytes)
{
	bool short_unmap;
	int ret;

	if (!bytes)
		return 0;
	if (!bank_live())
		return -EIO;

	short_unmap = remove_camera_range(CAMERA_IOVA, bytes);
	ret = camera_sync(bytes);
	if (ret || short_unmap || !extent_matches(CAMERA_IOVA, 0, bytes))
		return ret ? ret : -EIO;

	return 0;
}

static int insert_camera_range(unsigned long iova, phys_addr_t phys,
			       size_t bytes, size_t *installed, int prot)
{
	int ret;

	*installed = 0;
	while (*installed < bytes) {
		size_t progress = 0;

		ret = ops->map_pages(ops, iova + *installed,
				     phys + *installed, SZ_4K, 1, prot,
				     GFP_KERNEL, &progress);
		if (progress != 0 && progress != SZ_4K)
			return -EUCLEAN;
		*installed += progress;
		if (ret || !progress)
			return ret ? ret : -EIO;
	}

	return 0;
}

static int insert_camera_pages(size_t bytes, size_t *installed)
{
	phys_addr_t phys = CAMERA_POOL_START + CAMERA_OFFSET;
	int ret;

	ret = insert_camera_range(CAMERA_IOVA, phys, bytes, installed, IOMMU_WRITE);
	if (!ret)
		ret = camera_sync(bytes);
	if (ret)
		return ret;

	if (!extent_matches(CAMERA_IOVA, phys, bytes) ||
	    !extent_matches(CAMERA_IOVA - CAMERA_GUARD_SIZE, 0, CAMERA_GUARD_SIZE) ||
	    !extent_matches(CAMERA_IOVA + bytes, 0, CAMERA_GUARD_SIZE))
		return -EIO;

	return 0;
}

static bool camera_pair_guards(size_t b_bytes)
{
	return extent_matches(CAMERA_IOVA - CAMERA_GUARD_SIZE, 0, CAMERA_GUARD_SIZE) &&
		extent_matches(CAMERA_IOVA + CAMERA_SLOT_BYTES, 0,
			       CAMERA_SLOT_B_IOVA - CAMERA_IOVA - CAMERA_SLOT_BYTES) &&
		extent_matches(CAMERA_SLOT_B_IOVA + b_bytes, 0, CAMERA_GUARD_SIZE);
}

static int insert_camera_pair(size_t installed[2], bool cq)
{
 size_t b_bytes = cq ? RAWA_CQ_BYTES : CAMERA_SLOT_BYTES;
	int ret;

	ret = insert_camera_range(CAMERA_IOVA, CAMERA_POOL_START + CAMERA_OFFSET,
				  CAMERA_SLOT_BYTES, &installed[0], IOMMU_WRITE);
	if (!ret)
		ret = insert_camera_range(CAMERA_SLOT_B_IOVA, CAMERA_SLOT_B_PHYS,
					  b_bytes, &installed[1], cq ? IOMMU_READ : IOMMU_WRITE);
	if (!ret)
		ret = camera_sync(CAMERA_PAIR_SPAN);
	if (ret)
		return ret;

	if (!extent_matches(CAMERA_IOVA, CAMERA_POOL_START + CAMERA_OFFSET,
			    CAMERA_SLOT_BYTES) ||
	    !extent_matches(CAMERA_SLOT_B_IOVA, CAMERA_SLOT_B_PHYS, b_bytes) ||
	    !camera_pair_guards(b_bytes))
		return -EIO;
	return 0;
}

static int insert_camera_stats(size_t *installed)
{
	int ret = insert_camera_range(RAWA_STATS_IOVA, RAWA_STATS_PHYS,
				      RAWA_STATS_BYTES, installed, IOMMU_WRITE);

	if (!ret)
		ret = camera_sync(RAWA_STATS_SPAN);
	if (ret)
		return ret;
	if (!extent_matches(RAWA_STATS_IOVA, RAWA_STATS_PHYS, RAWA_STATS_BYTES) ||
	    !extent_matches(RAWA_STATS_IOVA - CAMERA_GUARD_SIZE, 0, CAMERA_GUARD_SIZE) ||
	    !extent_matches(RAWA_STATS_IOVA + RAWA_STATS_BYTES, 0, CAMERA_GUARD_SIZE))
		return -EIO;
	return 0;
}

/* Removed before the pair: the pair's final check spans these IOVAs. */
static int remove_camera_stats(size_t bytes)
{
	bool short_unmap;
	int ret;

	if (!bytes)
		return 0;
	if (!bank_live())
		return -EIO;
	short_unmap = remove_camera_range(RAWA_STATS_IOVA, bytes);
	ret = camera_sync(RAWA_STATS_SPAN);
	if (ret || short_unmap ||
	    !extent_matches(RAWA_STATS_IOVA - CAMERA_GUARD_SIZE, 0,
			    RAWA_STATS_BYTES + 2 * CAMERA_GUARD_SIZE))
		return ret ? ret : -EIO;
	return 0;
}

static int remove_camera_pair(size_t a_bytes, size_t b_bytes)
{
	bool short_unmap;
	int ret;

	if (!a_bytes && !b_bytes)
		return 0;
	if (!bank_live())
		return -EIO;

	short_unmap = remove_camera_range(CAMERA_IOVA, a_bytes);
	short_unmap |= remove_camera_range(CAMERA_SLOT_B_IOVA, b_bytes);
	ret = camera_sync(CAMERA_PAIR_SPAN);
	if (ret || short_unmap ||
	    !extent_matches(CAMERA_IOVA - CAMERA_GUARD_SIZE, 0,
			    CAMERA_PAIR_SPAN + 2 * CAMERA_GUARD_SIZE))
		return ret ? ret : -EIO;
	return 0;
}

static bool camera_pool_matches(struct device_node *node)
{
	struct device_node *pool;
	struct reserved_mem *rmem;
	bool valid;

	pool = of_parse_phandle(node, "memory-region", 0);
	if (!pool)
		return false;

	rmem = of_reserved_mem_lookup(pool);
	valid = rmem && rmem->base == CAMERA_POOL_START &&
		rmem->size == CAMERA_POOL_SIZE &&
		of_property_read_bool(pool, "no-map") &&
		!of_property_read_bool(pool, "reusable");
	of_node_put(pool);
	return valid;
}

static bool camera_pool_owned(struct device *dev)
{
	struct resource res;

	return of_device_is_compatible(dev->of_node, "nothing,cmf-mt6878-camsv-e") &&
	       !of_address_to_resource(dev->of_node, 0, &res) &&
	       res.start == CAMERA_CENTRAL_BASE && camera_pool_matches(dev->of_node);
}

static bool rawa_device_matches(struct device *dev, struct device *bank_power,
				const struct rawa_port_desc *port)
{
	struct device_node *raw = dev->of_node, *node;
	struct resource res;
	u32 larb_id;
	bool valid;

	if (!of_device_is_compatible(raw, "nothing,cmf-mt6878-rawa") ||
	    of_device_is_available(raw) ||
	    of_address_to_resource(raw, 0, &res) ||
	    res.start != RAWA_OUTER_BASE || resource_size(&res) != SZ_32K ||
	    of_address_to_resource(raw, 1, &res) ||
	    res.start != RAWA_INNER_BASE || resource_size(&res) != SZ_32K)
		return false;

	node = of_parse_phandle(raw, "mediatek,display-iommu-bank", 0);
	valid = node && node == bank_power->of_node;
	of_node_put(node);
	if (!valid)
		return false;

	node = of_parse_phandle(raw, port->phandle, 0);
	valid = node && !of_device_is_available(node) &&
		of_device_is_compatible(node, "mediatek,mt6878-smi-larb") &&
		!of_property_read_u32(node, "mediatek,larb-id", &larb_id) &&
		larb_id == port->larb_id && !of_address_to_resource(node, 0, &res) &&
		res.start == port->base && resource_size(&res) == SZ_4K;
	of_node_put(node);
	if (!valid)
		return false;

	/* The immutable Stage 104 description binds the shared reserved pool here. */
	node = of_find_compatible_node(NULL, NULL, "nothing,cmf-mt6878-camsv-e");
	valid = node && !of_address_to_resource(node, 0, &res) &&
		res.start == CAMERA_CENTRAL_BASE && camera_pool_matches(node);
	of_node_put(node);
	return valid;
}

static void __iomem *rawa_port_get(const struct rawa_port_desc *port)
{
	void __iomem *larb;

	if (!request_mem_region(port->base, SZ_4K, port->region))
		return ERR_PTR(-EBUSY);
	larb = ioremap(port->base, SZ_4K);
	if (!larb) {
		release_mem_region(port->base, SZ_4K);
		return ERR_PTR(-ENOMEM);
	}
	return larb;
}

static void rawa_port_put(const struct rawa_port_desc *port, void __iomem *larb)
{
	if (!larb)
		return;
	iounmap(larb);
	release_mem_region(port->base, SZ_4K);
}

static bool rawa_port_idle(void)
{
	unsigned int p = camera.rawa_port->index;

	return !readl(camera.rawa_larb + LARB_PORT_OSTD(p)) &&
	       !readl(camera.rawa_larb + LARB_PORT_INT_OSTD(p));
}

static u32 rawa_port_translated(void)
{
	return (camera.rawa_port_saved & ~RAWA_BANK_SEL) | F_MMU_EN;
}

static int rawa_port_arm(void)
{
	void __iomem *reg = camera.rawa_larb + LARB_NONSEC_CON(camera.rawa_port->index);
	u32 saved = readl(reg);

	/* The known route stays intact. Refuse an unexplained fabric route. */
	if ((saved & RAWA_PATH_SEL) || !rawa_port_idle())
		return -EBUSY;
	camera.rawa_port_saved = saved;
	camera.rawa_port_written = true;
	writel(rawa_port_translated(), reg);
	return readl(reg) == rawa_port_translated() ? 0 : -EIO;
}

static int rawa_port_restore(void)
{
	void __iomem *reg = camera.rawa_larb + LARB_NONSEC_CON(camera.rawa_port->index);

	if (!camera.rawa_port_written)
		return 0;
	if (readl(reg) != rawa_port_translated() || !rawa_port_idle())
		return -EIO;
	writel(camera.rawa_port_saved, reg);
	return readl(reg) == camera.rawa_port_saved ? 0 : -EIO;
}

static bool camera_fault_pending(void)
{
	struct bank_fault f = read_fault();

	latch_runtime_fault(&f, classify_fault(&f));
	return camera_blocked;
}

/* A single translation lease keeps both the carveout and bank power held. */
static bool rawa_cqi_idle(void)
{
	unsigned int p = rawa_cqi.index;

	return !readl(camera.cqi_larb + LARB_PORT_OSTD(p)) &&
	       !readl(camera.cqi_larb + LARB_PORT_INT_OSTD(p));
}

static u32 rawa_cqi_translated(void)
{
	return (camera.cqi_saved & ~RAWA_BANK_SEL) | F_MMU_EN;
}

static int rawa_cqi_arm(void)
{
	void __iomem *reg = camera.cqi_larb + LARB_NONSEC_CON(rawa_cqi.index);
	u32 saved = readl(reg);

	/* The known route stays intact. Refuse an unexplained fabric route. */
	if ((saved & RAWA_PATH_SEL) || !rawa_cqi_idle())
		return -EBUSY;
	camera.cqi_saved = saved;
	camera.cqi_written = true;
	writel(rawa_cqi_translated(), reg);
	return readl(reg) == rawa_cqi_translated() ? 0 : -EIO;
}

static bool rawa_stats_port_idle(unsigned int p)
{
	return !readl(camera.cqi_larb + LARB_PORT_OSTD(p)) &&
	       !readl(camera.cqi_larb + LARB_PORT_INT_OSTD(p));
}

static bool rawa_stats_idle(void)
{
	unsigned long ports = RAWA_STATS_PORTS;
	unsigned int p;

	for_each_set_bit(p, &ports, 16)
		if (!rawa_stats_port_idle(p))
			return false;
	return true;
}

static u32 rawa_stats_translated(unsigned int p)
{
	return (camera.stats_saved[p] & ~RAWA_BANK_SEL) | F_MMU_EN;
}

/* Check every port before writing any; then translate each with readback. */
static int rawa_stats_arm(void)
{
	unsigned long ports = RAWA_STATS_PORTS;
	unsigned int p;

	for_each_set_bit(p, &ports, 16) {
		u32 saved = readl(camera.cqi_larb + LARB_NONSEC_CON(p));

		if ((saved & RAWA_PATH_SEL) || !rawa_stats_port_idle(p))
			return -EBUSY;
		camera.stats_saved[p] = saved;
	}
	for_each_set_bit(p, &ports, 16) {
		void __iomem *reg = camera.cqi_larb + LARB_NONSEC_CON(p);

		camera.stats_written |= BIT(p);
		writel(rawa_stats_translated(p), reg);
		if (readl(reg) != rawa_stats_translated(p))
			return -EIO;
	}
	return 0;
}

static int rawa_stats_restore(void)
{
	unsigned long ports = camera.stats_written;
	unsigned int p;

	for_each_set_bit(p, &ports, 16)
		if (readl(camera.cqi_larb + LARB_NONSEC_CON(p)) != rawa_stats_translated(p) ||
		    !rawa_stats_port_idle(p))
			return -EIO;
	for_each_set_bit(p, &ports, 16) {
		void __iomem *reg = camera.cqi_larb + LARB_NONSEC_CON(p);

		writel(camera.stats_saved[p], reg);
		if (readl(reg) != camera.stats_saved[p])
			return -EIO;
		camera.stats_written &= ~BIT(p);
	}
	return 0;
}

static int rawa_cqi_restore(void)
{
	void __iomem *reg = camera.cqi_larb + LARB_NONSEC_CON(rawa_cqi.index);

	if (!camera.cqi_written)
		return 0;
	if (readl(reg) != rawa_cqi_translated() || !rawa_cqi_idle())
		return -EIO;
	writel(camera.cqi_saved, reg);
	return readl(reg) == camera.cqi_saved ? 0 : -EIO;
}

static int camera_map(struct device *dev, struct module *owner,
		      void (*stop)(void *data), void *data,
		      size_t bytes, bool paired, const struct rawa_port_desc *rawa,
		      u64 *cookie, dma_addr_t *iova)
{
	struct device *bank_power = READ_ONCE(bank_dev);
	void __iomem *rawa_larb = NULL, *cqi_larb = NULL;
 bool stats = rawa == &rawa_yuvo_stats;
 bool cq = rawa == &rawa_yuvo_cq || stats;
	unsigned long flags;
	size_t installed[3] = {};
	bool keep_power = false;
	int ret, rollback_ret;

	if (!bank_power || !mt6878_disp_iommu_attached())
		return -EAGAIN;
	if (!dev || !stop || !cookie || !iova || !bytes ||
	    bytes > CAMERA_MAX_SIZE || !IS_ALIGNED(bytes, SZ_4K))
		return -EINVAL;
	if (rawa ? (!rawa_device_matches(dev, bank_power, rawa) ||
     (cq && !rawa_device_matches(dev, bank_power, &rawa_cqi))) : !camera_pool_owned(dev))
		return -EINVAL;

	ret = pm_runtime_resume_and_get(bank_power);
	if (ret < 0)
		return ret;

	mutex_lock(&state_lock);
	if (rawa) {
		if (camera_exclusion != CAMERA_EXCLUSION_RAWA || rawa_claimant != current) {
			ret = -EPERM;
			goto out;
		}
	} else if (camera_exclusion == CAMERA_EXCLUSION_RAWA ||
		   camera_exclusion == CAMERA_EXCLUSION_BROKER_RETAINED) {
		ret = -EBUSY;
		goto out;
	}
	if (quarantined || !bank_live()) {
		ret = -EIO;
		goto out;
	}
	if (camera.dev) {
		ret = -EBUSY;
		goto out;
	}

	spin_lock_irqsave(&fault_lock, flags);
	ret = camera_fault_pending() ? -EIO : 0;
	spin_unlock_irqrestore(&fault_lock, flags);
	if (ret)
		goto out;

	if (!window_checked) {
		if ((pool_base < CAMERA_WINDOW_END &&
		     pool_base + pool_size > CAMERA_WINDOW_START) ||
		    !extent_matches(CAMERA_WINDOW_START, 0,
				    CAMERA_WINDOW_END - CAMERA_WINDOW_START)) {
			ret = -EBUSY;
			goto out;
		}
		window_checked = true;
	}
	if (!extent_matches(CAMERA_IOVA - CAMERA_GUARD_SIZE, 0,
			    (paired ? (stats ? RAWA_STATS_SPAN : CAMERA_PAIR_SPAN) : bytes) +
			    2 * CAMERA_GUARD_SIZE)) {
		ret = -EBUSY;
		goto out;
	}
	if (rawa) {
		rawa_larb = rawa_port_get(rawa);
		if (IS_ERR(rawa_larb)) {
			ret = PTR_ERR(rawa_larb);
			rawa_larb = NULL;
			goto out;
		}
	}
	if (cq) {
  cqi_larb = rawa_port_get(&rawa_cqi);
  if (IS_ERR(cqi_larb)) { ret = PTR_ERR(cqi_larb); cqi_larb = NULL; goto out; }
 }
 if (!try_module_get(owner)) {
		ret = -ENODEV;
		goto out;
	}

	ret = paired ? insert_camera_pair(installed, cq) : insert_camera_pages(bytes, &installed[0]);
	if (!ret && stats)
		ret = insert_camera_stats(&installed[2]);
	if (ret)
		goto rollback;

	spin_lock_irqsave(&fault_lock, flags);
	if (camera_fault_pending()) {
		spin_unlock_irqrestore(&fault_lock, flags);
		ret = -EIO;
		goto rollback;
	}

	/* Enable fault sources without clearing latches or changing routes. */
	camera.int_control0 = readl(bank + REG_INT_CONTROL0) & ~F_INT_CLEAR;
	camera.int_main = readl(bank + REG_INT_MAIN);
	writel(camera.int_control0 | L2_FAULTS, bank + REG_INT_CONTROL0);
	writel(camera.int_main | GENMASK(13, 0), bank + REG_INT_MAIN);
	if ((readl(bank + REG_INT_MAIN) & F_TF) != F_TF) {
		writel(camera.int_main, bank + REG_INT_MAIN);
		writel(camera.int_control0, bank + REG_INT_CONTROL0);
		ret = -EIO;
		if (rawa && (readl(bank + REG_INT_MAIN) != camera.int_main ||
			     readl(bank + REG_INT_CONTROL0) != camera.int_control0))
			ret = -EUCLEAN;
		spin_unlock_irqrestore(&fault_lock, flags);
		goto rollback;
	}
	camera.dev = get_device(dev);
	camera.owner = owner;
	camera.stop = stop;
	camera.data = data;
	camera.bytes = bytes;
	camera.paired = paired;
 camera.cq = cq;
 camera.stats = stats;
 camera.cqi_larb = cqi_larb;
	camera.rawa_larb = rawa_larb;
	camera.rawa_port = rawa;
	if (!++next_cookie)
		++next_cookie;
	camera.cookie = next_cookie;
	fault_irq_enabled = true;
	spin_unlock_irqrestore(&fault_lock, flags);
	enable_irq(fault_irq);

	*cookie = camera.cookie;
	iova[0] = CAMERA_IOVA;
	if (paired)
		iova[1] = CAMERA_SLOT_B_IOVA;
	if (stats)
		iova[2] = RAWA_STATS_IOVA;
	mutex_unlock(&state_lock);
	return 0;

rollback:
	rollback_ret = remove_camera_stats(installed[2]);
	rollback_ret = rollback_ret ?: (paired ? remove_camera_pair(installed[0], installed[1]) :
				remove_camera_pages(installed[0]));
	if (ret == -EUCLEAN || rollback_ret) {
		quarantined = true;
		keep_power = true;
		pr_err("cmf-dispiommu: camera map rollback uncertain; keeping pool and bank pinned\n");
		if (rawa) {
			/* No cookie was issued and no stop callback can be called. */
			spin_lock_irqsave(&fault_lock, flags);
			camera.releasing = true;
			camera.dev = get_device(dev);
			camera.owner = owner;
			camera.rawa_larb = rawa_larb;
   camera.cq = cq; camera.stats = stats; camera.cqi_larb = cqi_larb; cqi_larb = NULL;
			camera.rawa_port = rawa;
			spin_unlock_irqrestore(&fault_lock, flags);
			rawa_larb = NULL;
			ret = -EUCLEAN;
			goto out;
		}
	}
	module_put(owner);
out:
 rawa_port_put(&rawa_cqi, cqi_larb);
	if (rawa)
		rawa_port_put(rawa, rawa_larb);
	mutex_unlock(&state_lock);
	/* Exactly one failed transaction retains a power hold on quarantine. */
	if (!keep_power)
		pm_runtime_put(bank_power);
	return ret;
}
int mt6878_disp_iommu_camera_map(struct device *dev, struct module *owner,
			       void (*stop)(void *data), void *data,
			       size_t bytes, u64 *cookie, dma_addr_t *iova)
{
	return camera_map(dev, owner, stop, data, bytes, false, NULL, cookie, iova);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_camera_map);

int mt6878_disp_iommu_camera_map_slots(struct device *dev, struct module *owner,
				     void (*stop)(void *data), void *data,
				     u64 *cookie, dma_addr_t iova[2])
{
	return camera_map(dev, owner, stop, data, CAMERA_SLOT_BYTES, true, NULL,
			  cookie, iova);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_camera_map_slots);

int mt6878_disp_iommu_rawa_map(struct device *dev, struct module *owner,
			     unsigned int port, void (*stop)(void *data), void *data,
			     u64 *cookie, dma_addr_t *iova)
{
	const struct rawa_port_desc *desc;

	if (port == MT6878_RAWA_PORT_IMGO)
		desc = &rawa_imgo;
	else if (port == MT6878_RAWA_PORT_YUVO)
		desc = &rawa_yuvo;
	else
		return -EINVAL;
	if (!owner)
		return -EINVAL;

	return camera_map(dev, owner, stop, data, CAMERA_SLOT_BYTES, false, desc,
			  cookie, iova);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_rawa_map);

/* Caller holds RAWA and both LARB clocks; one cookie pins both extents. */
int mt6878_disp_iommu_rawa_cq_map(struct device *dev, struct module *owner,
 void (*stop)(void *), void *data, u64 *cookie, dma_addr_t iova[2])
{
 return camera_map(dev, owner, stop, data, CAMERA_SLOT_BYTES, true,
                   &rawa_yuvo_cq, cookie, iova);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_rawa_cq_map);

/* Am33: the CQ pair plus the statistics extent and translated LARB16 ports. */
int mt6878_disp_iommu_rawa_stats_map(struct device *dev, struct module *owner,
 void (*stop)(void *), void *data, u64 *cookie, dma_addr_t iova[3])
{
 return camera_map(dev, owner, stop, data, CAMERA_SLOT_BYTES, true,
                   &rawa_yuvo_stats, cookie, iova);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_rawa_stats_map);

static int camera_arm_writer(struct device *dev, u64 cookie, bool rearm,
			     int (*arm)(void *data), void *data)
{
	unsigned long flags;
	int ret = -ESTALE;

	if (!arm)
		return -EINVAL;

	mutex_lock(&state_lock);
	if (!camera.dev || camera.dev != dev || camera.cookie != cookie ||
	    camera.releasing)
		goto out;

	spin_lock_irqsave(&fault_lock, flags);
	if (quarantined || !bank_live() || camera_fault_pending())
		ret = -EIO;
	else if (rearm && (!camera.paired || !camera.armed || camera.cq))
		ret = -EINVAL;
	else if (!rearm && camera.armed)
		ret = -EBUSY;
	else {
		/* A failed arm callback may already have touched registers. */
		camera.armed = true;
		ret = camera.rawa_larb ? rawa_port_arm() : 0;
  if (!ret && camera.cq) ret = rawa_cqi_arm();
  if (!ret && camera.stats) ret = rawa_stats_arm();
		if (!ret)
			ret = arm(data);
	}
	if (ret && camera.rawa_larb && !rearm)
		quarantined = true;
	spin_unlock_irqrestore(&fault_lock, flags);
out:
	mutex_unlock(&state_lock);
	return ret;
}
int mt6878_disp_iommu_camera_arm(struct device *dev, u64 cookie,
                               int (*arm)(void *data), void *data)
{
	return camera_arm_writer(dev, cookie, false, arm, data);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_camera_arm);

int mt6878_disp_iommu_camera_rearm_slots(struct device *dev, u64 cookie,
                                       bool drained, int (*arm)(void *data),
                                       void *data)
{
	if (!drained)
		return -EBUSY;
	return camera_arm_writer(dev, cookie, true, arm, data);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_camera_rearm_slots);

int mt6878_disp_iommu_camera_unmap(struct device *dev, u64 cookie, bool drained)
{
	struct device *power = READ_ONCE(bank_dev);
	const struct rawa_port_desc *rawa_port;
	void __iomem *rawa_larb, *cqi_larb;
	struct module *owner;
	unsigned long flags;
	int ret = -ESTALE;

	mutex_lock(&state_lock);
	if (!camera.dev || camera.dev != dev || camera.cookie != cookie ||
	    camera.releasing)
		goto out;
	if (quarantined || (camera.armed && !drained) || !bank_live() ||
	    (camera.rawa_larb && (!drained || !rawa_port_idle())) ||
     (camera.cq && (!drained || !rawa_cqi_idle())) ||
     (camera.stats && !rawa_stats_idle())) {
		quarantined = true;
		ret = -EBUSY;
		goto out;
	}

	spin_lock_irqsave(&fault_lock, flags);
	if (camera.rawa_larb && camera_fault_pending()) {
		spin_unlock_irqrestore(&fault_lock, flags);
		ret = -EIO;
		goto quarantine;
	}
	camera.releasing = true;
	camera_fault_pending();
	mask_bank_irq();
	spin_unlock_irqrestore(&fault_lock, flags);
	mutex_unlock(&state_lock);

	synchronize_irq(fault_irq);
	flush_work(&camera_stop);

	mutex_lock(&state_lock);
	if (!bank_live()) {
		ret = -EIO;
		goto quarantine;
	}
	if (camera.paired || camera.rawa_larb) {
		/* An IRQ may have arrived between the driver's drain and unmap. */
		spin_lock_irqsave(&fault_lock, flags);
		ret = camera_fault_pending() ? -EIO : 0;
		spin_unlock_irqrestore(&fault_lock, flags);
		if (ret)
			goto quarantine;
	}
	writel(camera.int_main, bank + REG_INT_MAIN);
	writel(camera.int_control0, bank + REG_INT_CONTROL0);
	ret = camera.stats ? remove_camera_stats(RAWA_STATS_BYTES) : 0;
	ret = ret ?: (camera.paired ? remove_camera_pair(CAMERA_SLOT_BYTES, camera.cq ? RAWA_CQ_BYTES : CAMERA_SLOT_BYTES) :
			      remove_camera_pages(camera.bytes));
	if (ret)
		goto quarantine;
	if (!camera.paired && !extent_matches(CAMERA_IOVA - CAMERA_GUARD_SIZE, 0,
					      camera.bytes + 2 * CAMERA_GUARD_SIZE)) {
		ret = -EIO;
		goto quarantine;
	}

	spin_lock_irqsave(&fault_lock, flags);
	if (camera_fault_pending() && (camera.paired || camera.rawa_larb)) {
		spin_unlock_irqrestore(&fault_lock, flags);
		ret = -EIO;
		goto quarantine;
	}
	rawa_larb = camera.rawa_larb;
	rawa_port = camera.rawa_port;
	if (rawa_larb) {
		ret = camera.cq ? rawa_cqi_restore() : 0;
  ret = ret ?: (camera.stats ? rawa_stats_restore() : 0);
  ret = ret ?: rawa_port_restore();
		if (ret || camera_fault_pending()) {
			spin_unlock_irqrestore(&fault_lock, flags);
			ret = -EIO;
			goto quarantine;
		}
	}
	cqi_larb = camera.cqi_larb;
 owner = camera.owner;
	camera = (struct camera_lease) {};
	spin_unlock_irqrestore(&fault_lock, flags);
	mutex_unlock(&state_lock);
	put_device(dev);
	module_put(owner);
	if (rawa_larb)
		rawa_port_put(rawa_port, rawa_larb);
 rawa_port_put(&rawa_cqi, cqi_larb);
	pm_runtime_put(power);
	return 0;

quarantine:
	quarantined = true;
	pr_err("cmf-dispiommu: camera unmap uncertain; keeping lease and bank pinned\n");
out:
	mutex_unlock(&state_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_camera_unmap);


/*
 * Stage 105 F1b: take the scanout pool from the live DT so a resized
 * native-scanout node needs no kernel change. The module parameters stay
 * the fallback when the node is absent or unusable.
 */
static void pool_from_dt(void)
{
	struct device_node *np;
	struct reserved_mem *rmem;

	np = of_find_node_by_path("/reserved-memory/native-scanout");
	if (!np)
		return;
	rmem = of_reserved_mem_lookup(np);
	if (rmem && rmem->size && of_property_read_bool(np, "no-map") &&
	    !of_property_read_bool(np, "reusable")) {
		pool_base = rmem->base;
		pool_size = rmem->size;
		pr_info("cmf-dispiommu: native-scanout pool %#lx + %#lx from DT\n",
			pool_base, pool_size);
	}
	of_node_put(np);
}

static const char *run(struct device *dev)
{
	struct io_pgtable_cfg pcfg = {
		.quirks = IO_PGTABLE_QUIRK_ARM_NS | IO_PGTABLE_QUIRK_NO_PERMS |
			  IO_PGTABLE_QUIRK_ARM_MTK_EXT | IO_PGTABLE_QUIRK_ARM_MTK_TTBR_EXT,
		.pgsize_bitmap = SZ_4K,
		.ias = 34,
		.oas = 35,
		.coherent_walk = true,
		.iommu_dev = dev,
	};
	unsigned long r[ARRAY_SIZE(regions)];
	unsigned long secbank, dispva;
	u32 addr, pitch, live, ctrl, t2b4, t2b5;
	s64 us, us_trig = -1;
	bool triggered = false;
	unsigned int i;
	int ret;

	/* A. Checks and the Linux table; nothing outside Linux memory changes. */
	if (smc(HYP_TYPE2_EN, 0, 0, 0) != 1)
		return "SKIP: GenieZone Type 2 not reported";
	if (readl(cfg + MMINFRA_CG0_STA) & CG_GCE_D)
		return "SKIP: GCE-D core clock gated";
	snapshot("before");
	pool_from_dt();
	addr = readl(ovl + OVL_L0_ADDR);
	pitch = readl(ovl + OVL_L0_PITCH) & 0xffff;
	if (pool_base + pool_size > SZ_4G || (pool_base | pool_size) & (SZ_4K - 1) ||
	    addr < pool_base || addr >= pool_base + pool_size || !pitch)
		return "SKIP: scanout address outside the framebuffer pool";
	if (readl(bank + REG_PT_BASE) != FW_PT_BASE)
		return "SKIP: bank 0 not on the firmware table";
	if (attach_fault() || (readl(larb + LARB_NONSEC_CON(RDMA0_PORT)) & F_MMU_EN) ||
	    (readl(bank + REG_INVALIDATE) & (F_ALL_INVLD | F_INV_RANGE)))
		return "SKIP: bank 0 fault, busy invalidate or RDMA0 already translated";
	if (readl(gce + T29_ENABLE))
		return "SKIP: thread 29 already enabled";
	ops = alloc_io_pgtable_ops(ARM_V7S, &pcfg, NULL);
	if (!ops)
		return "SKIP: page table allocation failed";
	ret = map_identity(pool_base, pool_base, pool_size);
	if (ret)
		return "SKIP: identity map failed";
	pr_info("cmf-dispiommu: table ttbr=%#x, %lu pages, scanout %#x\n",
		pcfg.arm_v7s_cfg.ttbr, pool_size >> 12, addr);
	if (dry_run)
		return "SKIP: dry run, phase A passed";

	/* B. Token reset and secure bank init. Screen unaffected. */
	writel(TOKEN_START, gce + GCE_SYNC_TOKEN_UPD);
	writel(TOKEN_END, gce + GCE_SYNC_TOKEN_UPD);
	secbank = smc(MTK_IOMMU_SECURE_CONTROL, SECBANK_INIT_DISP, 0, 0);
	pr_info("cmf-dispiommu: SECURE_BANK_INIT a0=%#lx\n", secbank);
	if (secbank)
		return "SKIP: SECURE_BANK_INIT failed; display unchanged";

	/* C + D back to back: no logging pauses until RDMA0 is translated. */
	dispva = smc(MTK_SIP_CMDQ_CONTROL, CMDQ_ENABLE_DISP_VA, 0, 0);
	us = wait_end(20);
	if (us < 0 && !token(TOKEN_START)) {
		writel(TOKEN_UPD_SET | TOKEN_START, gce + GCE_SYNC_TOKEN_UPD);
		triggered = true;
		us_trig = wait_end(100);
	}
	t2b4 = token(TOKEN_START);
	t2b5 = token(TOKEN_END);
	if (!t2b5) {
		pr_info("cmf-dispiommu: DISP_VA a0=%#lx triggered=%d 0x2b4=%#x 0x2b5=%#x\n",
			dispva, triggered, t2b4, t2b5);
		return "FAIL: display-VA program did not complete; RDMA0 left in bypass";
	}
	for (i = 0; i < ARRAY_SIZE(regions); i++)
		r[i] = smc(HYP_REG_REGION, regions[i].base >> 12, regions[i].size >> 12,
			   HYP_TABLE);
	ctrl = readl(bank + REG_CTRL);
	writel(ctrl | F_SYNC_INVLDT_EN, bank + REG_CTRL);
	writel(pcfg.arm_v7s_cfg.ttbr, bank + REG_PT_BASE);	/* the only PT_BASE write */
	live = readl(bank + REG_PT_BASE);
	ret = live ? sync_range(pool_base, pool_size) : -EIO;
	if (!ret && !attach_fault() &&
	    ns_lookup(pool_base) == pool_base &&
	    ns_lookup(addr & ~0xfffU) == (addr & ~0xfffU) &&
	    ns_lookup(pool_base + pool_size - SZ_4K) == pool_base + pool_size - SZ_4K)
		set_port(true);
	else
		ret = ret ? ret : -EIO;

	/* Log what happened, now that the picture is back (or not). */
	pr_info("cmf-dispiommu: DISP_VA a0=%#lx 0x2b5 after %lld us%s%lld us, 0x2b4=%#x\n",
		dispva, us, triggered ? ", trigger " : ", trigger -", us_trig, t2b4);
	pr_info("cmf-dispiommu: regions %#lx %#lx %#lx, ttbr %#x -> %#x, sync %d\n",
		r[0], r[1], r[2], pcfg.arm_v7s_cfg.ttbr, live, ret);
	snapshot("translated");
	if (ret || r[0] || r[1] || r[2])
		return "FAIL: bank 0 attach or GenieZone mirror check failed; screen black until reboot";

	/* E. Watch for faults. */
	for (i = 0; i < watch_ms; i += 50) {
		if (attach_fault()) {
			set_port(false);
			snapshot("fault");
			return "FAIL: bank 0 fault; RDMA0 returned to bypass (screen black until reboot)";
		}
		msleep(50);
	}
	attach_fault();
	snapshot("final");
	live_ttbr = live;
	WRITE_ONCE(attached, true);
	return "PASS: RDMA0 translated through bank 0";
}

static bool enable = true;
module_param(enable, bool, 0444);
MODULE_PARM_DESC(enable, "Switch native scanout to translated (bank 0) after the first CRTC enable");

static unsigned long attach_once;

static void attach_work_fn(struct work_struct *work)
{
	struct platform_device *pdev;
	const char *result;

	if (!enable) {
		pr_info("cmf-dispiommu: SKIP: disabled (mt6878_disp_iommu.enable=0)\n");
		return;
	}
	cfg = ioremap(MMINFRA_CFG_BASE, SZ_4K);
	bank = ioremap(BANK0_BASE, SZ_4K);
	larb = ioremap(LARB0_BASE, SZ_4K);
	ovl = ioremap(OVL0_BASE, SZ_4K);
	gce = ioremap(GCED_BASE, 0x4000);
	if (!cfg || !bank || !larb || !ovl || !gce) {
		pr_err("cmf-dispiommu: SKIP: ioremap failed\n");
		return;
	}
	pdev = platform_device_register_simple("mt6878-disp-iommu", -1, NULL, 0);
	if (IS_ERR(pdev)) {
		pr_err("cmf-dispiommu: SKIP: device registration failed\n");
		return;
	}
	mutex_lock(&state_lock);
	result = run(&pdev->dev);
	mutex_unlock(&state_lock);
	pr_info("cmf-dispiommu: %s\n", result);
}
static DECLARE_DELAYED_WORK(attach_work, attach_work_fn);

/* Called by the native CRTC after a successful enable; acts once per boot. */
void mt6878_disp_iommu_schedule_attach(void)
{
	if (test_and_set_bit(0, &attach_once))
		return;
	schedule_delayed_work(&attach_work, msecs_to_jiffies(3000));
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_schedule_attach);

bool mt6878_disp_iommu_attached(void)
{
	return READ_ONCE(attached);
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_attached);

/*
 * After a real DISP power-on: re-run the firmware display-VA program and
 * re-translate RDMA0. Bank 0 (MM_INFRA) keeps the Linux table across the
 * DISP cycle. No-op unless attached. Process context; may wait ~120 ms.
 */
int mt6878_disp_iommu_reapply(void)
{
	struct bank_fault f;
	enum bank_fault_kind kind;
	unsigned long flags;
	unsigned long dispva;
	s64 us, us_trig = -1;
	bool triggered = false;
	int ret = 0;

	if (!READ_ONCE(attached))
		return 0;
	mutex_lock(&state_lock);
	if (readl(cfg + MMINFRA_CG0_STA) & CG_GCE_D) {
		ret = -EHOSTDOWN;
		goto out;
	}
	if (readl(gce + T29_ENABLE)) {
		ret = -EBUSY;
		goto out;
	}
	writel(TOKEN_START, gce + GCE_SYNC_TOKEN_UPD);
	writel(TOKEN_END, gce + GCE_SYNC_TOKEN_UPD);
	dispva = smc(MTK_SIP_CMDQ_CONTROL, CMDQ_ENABLE_DISP_VA, 0, 0);
	us = wait_end(20);
	if (us < 0 && !token(TOKEN_START)) {
		writel(TOKEN_UPD_SET | TOKEN_START, gce + GCE_SYNC_TOKEN_UPD);
		triggered = true;
		us_trig = wait_end(100);
	}
	if (token(TOKEN_END))
		set_port(true);
	else
		ret = -ETIMEDOUT;
	spin_lock_irqsave(&fault_lock, flags);
	f = read_fault();
	kind = classify_fault(&f);
	if (camera_blocked && kind != BANK_FAULT_NONE)
		report_bank_fault(&f, kind);
	else
		latch_runtime_fault(&f, kind);
	spin_unlock_irqrestore(&fault_lock, flags);
	pr_info("cmf-dispiommu: reapply DISP_VA a0=%#lx end %lld us, trigger=%d %lld us, port2=%#x faults=%d ret=%d\n",
		dispva, us, triggered, us_trig, readl(larb + LARB_NONSEC_CON(RDMA0_PORT)),
		kind != BANK_FAULT_NONE, ret);
out:
	mutex_unlock(&state_lock);
	if (ret)
		pr_err("cmf-dispiommu: reapply failed: %d\n", ret);
	return ret;
}
EXPORT_SYMBOL_GPL(mt6878_disp_iommu_reapply);

MODULE_DESCRIPTION("MT6878 native translated scanout and display-VA after DISP power-on");
MODULE_LICENSE("GPL");
