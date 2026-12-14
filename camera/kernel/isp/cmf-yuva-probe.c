// SPDX-License-Identifier: GPL-2.0-only
#define pr_fmt(fmt) "cmf-yuva-probe: " fmt

#include <crypto/sha2.h>
#include <linux/blkdev.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_graph.h>
#include <linux/of_irq.h>
#include <linux/irq.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>
#include <linux/soc/mediatek/mt6878-disp-iommu.h>
#include <linux/cred.h>
#include <linux/namei.h>
#include <linux/vmalloc.h>
#include <linux/wait.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-event.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fh.h>
#include <media/v4l2-ioctl.h>
#include <linux/io.h>
#include <linux/hex.h>
#include <asm/cputype.h>

#include "cmf-gc16b3c-warm.h"
#include "seninf-port0-common.h"
/* The CP10 header also defines the IMGO trial, which this module never enters. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "probe-seninf.h"
#pragma GCC diagnostic pop
#include "yuva-core.h"
#include "am29-irq.h"
#include "am15-seninf.h"
#include "am23-owner.h"

static const char * const raw_clks[] = {
	"cam", "camtg", "cam2mm0-gals", "cam2mm1-gals", "cam-suba", "rawa-larbx",
	"rawa-cam", "rawa-camtg", "top-cam", "top-camtg", "top-camtm",
};
static const char * const larb_clks[] = { "apb", "smi", "gals0" };
static const char * const rx_clks[] = {
	"clk_top_seninf", "clk_top_seninf1", "clk_top_seninf2", "clk_top_seninf3",
	"clk_top_camtm", "clk_cam_cam", "clk_cam_camtg", "clk_cam_seninf",
};


#define CP12_BANK_BYTES SZ_32K
#define CP12_LARB17 0x1a027000
#define CP12_CAMSYS_MAIN 0x1a000000
#define AM16_D 3
#define AM18_E 4

#include "am31-snapshot.h"
#include "am54-payload.h"
#include "am60-smi.h"
#include "am63-route.h"
#include "am33-private.h"
struct cp9_hw {
	struct cp9 core; /* The CP10 SENINF helper uses this context. */
	struct platform_device *vcore_client;
	struct device *pd_vcore;
	struct clk *vcore_apb;
	bool power_vcore, vcore_apb_attempted, vcore_apb_voted;
	void __iomem *common0_status, *common1_status, *vcore_status, *vcore_gate;
	struct am63_route_sample route_samples[AM63_ROUTE_SAMPLES];
	unsigned int route_count;
	u32 vcore_gate_last;
	bool vcore_last_on;
	u8 *am70_frames[4]; /* Am70: frames 1, 15, 30 kept; the rest share [3] */
	/* Am72: YUV A interrupt (rawa node index 1, SPI 137). */
	int am72_irq;
	bool am72_on, am72_statusx_checked;
	atomic_t am72_int1, am72_int2, am72_pending, am72_err;
	unsigned int am72_irqs, am72_since_done, am72_storms, am72_done_irqs;
	u32 am72_statusx_after, am72_seen1, am72_seen2;
	wait_queue_head_t am72_wq;
	/* Am72b: a write-back view of the NV21 slot, invalidated before each copy. */
	void *am72b_slot;
	u64 am72b_inval_ns, am72b_inval_max_ns;
	unsigned int am72b_copies, am72b_samples, am72b_mismatch;
	unsigned int luma_q8;
	bool luma_valid;
	struct cp12 probe;
	struct platform_device *common, *raw, *rx;
	struct device *pd_main, *pd_raw, *pd_rx;
	struct device_node *larb16, *larb17;
	typeof(mt6878_disp_iommu_rawa_cq_map) *cq_map;
	typeof(mt6878_disp_iommu_rawa_stats_map) *stats_map;
 struct am23_blob cq_blob;
 struct am29_irq sof;
 bool excluded, power_main, power_raw, power_rx, release_uncertain;
	struct clk *clks[40];
	unsigned int num_clks, rx_clk_start;
	void __iomem *base[LARB16 + 1], *pool, *seninf;
	void __iomem *pages[ARRAY_SIZE(seninf_port0_pages)];
	u8 *scratch, *image;
	struct i2c_client *sensor;
	typeof(gc16b3c_warm_capture) *sensor_op;
	typeof(gc16b3c_warm_prepare_preview) *sensor_preview;
	u64 cookie;
	atomic_t fault;
	u32 trim, saved_route[ARRAY_SIZE(route_regs)], private_dm[CP12_DM_WORDS];
	u32 private_replay[ARRAY_SIZE(am16_destinations)];
 u32 private_init[ARRAY_SIZE(am27_init)];
 u32 private_image[ARRAY_SIZE(am31_dest)];
 u32 private_stats[AM33_STATS_DMAS*AM33_STATS_WORDS];
 u32 private_z[AM40_Z_WORDS];
 u32 *snapshot;
 bool snapshot_done;
 u8 *imgo_payload;
 bool imgo_payload_ready;
	struct cp9_seninf_snapshot route_snapshot;
	struct am15_csi_state csi;
	struct seninf_port0_failure phy_words[ARRAY_SIZE(seninf_port0_setup)];
	bool phy_started, route_changed, sensor_owned;
};

static unsigned int arm;
static unsigned int variant = 8;
static bool q2_trace;
module_param(q2_trace, bool, 0400);
MODULE_PARM_DESC(q2_trace, "Record Q2 TG handshakes and IMGO row byte counts");
static unsigned int imgo_sel;
module_param(imgo_sel, uint, 0400);
MODULE_PARM_DESC(imgo_sel, "Q IMGO tap (0 through 3)");
static bool imgo_off;
module_param(imgo_off, bool, 0400);
static bool dense_trace;
module_param(dense_trace, bool, 0400);
MODULE_PARM_DESC(dense_trace, "Am52: dense read-only REQ/RDY/TG/IMGO-position trace of the Q2 flow window");
static bool imgo_payload;
module_param(imgo_payload, bool, 0400);
MODULE_PARM_DESC(imgo_payload, "Am54: capture the first 64 KiB of the IMGO slot after DMA release");
static char *imgo_fmt;
module_param(imgo_fmt, charp, 0400);
MODULE_PARM_DESC(imgo_fmt, "Am54: IMGO_R1_FMT field scan (0 through 3, Q2P only)");
static bool imgo_wide;
module_param(imgo_wide, bool, 0400);
MODULE_PARM_DESC(imgo_wide, "Am55: 16-bit IMGO geometry (4640 B rows, stride 4640, 100 rows); Q2P format 0 only");
static bool imgo_narrow;
module_param(imgo_narrow, bool, 0400);
MODULE_PARM_DESC(imgo_narrow, "Am56: IMGO geometry matched to the tap-2 line (592 B rows, stride 592, 800 rows); Q2P format 0 only");
static bool am65_credit_trace;
module_param(am65_credit_trace, bool, 0400);
MODULE_PARM_DESC(am65_credit_trace, "One YUV credit with the scoped APB vote and route trace");
static bool am66_export;
module_param(am66_export, bool, 0400);
MODULE_PARM_DESC(am66_export, "Am66: Am65 plus peak TG frame size, so a clean frame releases and exports NV21");
static bool am67_post_vf;
module_param(am67_post_vf, bool, 0400);
MODULE_PARM_DESC(am67_post_vf, "Am67: Am66 plus the TG frame-size check after VF off");
static bool am68_stream;
module_param(am68_stream, bool, 0400);
MODULE_PARM_DESC(am68_stream, "Am68: Am67 streaming 8 YUV frames with per-frame credits");
static bool am69_one_ahead;
module_param(am69_one_ahead, bool, 0400);
MODULE_PARM_DESC(am69_one_ahead, "Am69: Am68 with one pre-VF credit, then one per frame");
static bool am70_copy;
module_param(am70_copy, bool, 0400);
MODULE_PARM_DESC(am70_copy, "Am70: Am69 for 30 frames, copying each frame out before the next credit");
static bool am72_irq;
module_param(am72_irq, bool, 0400);
MODULE_PARM_DESC(am72_irq, "Am72: Am70 driven by the YUV A interrupt (SPI 137)");
static bool am72b_wb;
module_param(am72b_wb, bool, 0400);
MODULE_PARM_DESC(am72b_wb, "Am72b: Am72 copying through a write-back view of the slot");
static bool am72c_long;
module_param(am72c_long, bool, 0400);
MODULE_PARM_DESC(am72c_long, "Am72c: Am72b for 300 frames (10 s) with summary logging");
static bool am72d_kick;
module_param(am72d_kick, bool, 0400);
MODULE_PARM_DESC(am72d_kick, "Am72d: Am72c kicking the sensor watchdog once a second");
static bool am73_v4l2;
module_param(am73_v4l2, bool, 0400);
MODULE_PARM_DESC(am73_v4l2, "Am73: register a V4L2 read() node; the first read starts the stream, the last close stops it");
static bool am74_restart;
module_param(am74_restart, bool, 0400);
MODULE_PARM_DESC(am74_restart, "Am74: after a clean stream stopped by close, the next read starts another");

static bool am64_apb_vote;
module_param(am64_apb_vote, bool, 0400);
MODULE_PARM_DESC(am64_apb_vote, "Temporarily vote for the camera-vcore APB clock during the no-credit capture");

static bool am63_route;
module_param(am63_route, bool, 0400);
MODULE_PARM_DESC(am63_route, "Read-only camera SMI path capture on no-credit Q2X");

static bool imgo_full;
module_param(imgo_full, bool, 0400);
MODULE_PARM_DESC(imgo_full, "Am57: Am56 geometry with 1744 rows in slots 5-7; LTMSHO/FHO move into slot 4; Q2P format 0 only");
static unsigned int yuv_credit;
module_param(yuv_credit, uint, 0400);
MODULE_PARM_DESC(yuv_credit, "Am58: YUV WFBC credit (1 before VF after a DB toggle, 2 also every frame, 3 before VF without the toggle); Q2X only");
/* Am59: mode 3 is Q2Y1b and saves under the Am59 stage directory. */
static const char *am58_dir(unsigned int m) { return m == 3 ? (am74_restart ? "/root/cmf-cp12-am77" : am73_v4l2 ? "/root/cmf-cp12-am73b" : am72d_kick ? "/root/cmf-cp12-am72d" : am72c_long ? "/root/cmf-cp12-am72c" : am72b_wb ? "/root/cmf-cp12-am72b" : am72_irq ? "/root/cmf-cp12-am72" : am70_copy ? "/root/cmf-cp12-am70" : am69_one_ahead ? "/root/cmf-cp12-am69" : am68_stream ? "/root/cmf-cp12-am68" : am67_post_vf ? "/root/cmf-cp12-am67" : am66_export ? "/root/cmf-cp12-am66" : am65_credit_trace ? "/root/cmf-cp12-am65" : "/root/cmf-cp12-am59") : "/root/cmf-cp12-am58"; }
static const char *am58_tag(unsigned int m) { return m == 3 ? "1b" : m == 2 ? "2" : "1"; }
static bool imgo_debug;
module_param(imgo_debug, bool, 0400);
MODULE_PARM_DESC(imgo_debug, "Am47: sample the IMGO DMA debug mux around the blocked handshake");
static bool imgo_wfbc;
module_param(imgo_wfbc, bool, 0400);
MODULE_PARM_DESC(imgo_wfbc, "Am46: enable IMGO write-count bit and enqueue once before VF");
static bool rawi;
module_param(rawi, bool, 0400);
MODULE_PARM_DESC(rawi, "Am49: feed RAW A from memory through RAWI_R5 instead of the TG");
static unsigned int mod3_disable;
module_param(mod3_disable, uint, 0400);
MODULE_PARM_DESC(mod3_disable, "Am48: MOD3 enable bits cleared after the stock image is applied");
static bool larb_tag;
module_param(larb_tag, bool, 0400);
MODULE_PARM_DESC(larb_tag, "Am45 Q2L: capture read-only LARB registers and tag the snapshot");
MODULE_PARM_DESC(imgo_off, "Am44 R: keep the Q IMGO_SEL tap but leave IMGO_R1 disabled (MOD5 stays stock)");
static char *dm_file, *replay_file, *init_file, *image_file_path, *stats_file, *z_file;
static bool snapshot;
static int result = -EINPROGRESS;
static bool pinned;
static struct debugfs_blob_wrapper image_blob;
static struct dentry *image_file;
module_param(arm, uint, 0400);
MODULE_PARM_DESC(arm, "1 requests the one guarded rung a-prime on exact 104e");
module_param(variant, uint, 0400);
MODULE_PARM_DESC(variant, "23=Am41 Q T plus IMGO_R1 (128 rows), 22=Am40 Z W plus 5 stock unresolved RAW words, 20=Am38 X W plus SOF CQ, 21=Am38 Y W plus CQ priority; 0=Am13 baseline, 1=CSI group 1, 2=CSI group 1 and PCSR tag 0 disabled, 3=guarded 2304x1296 stock configuration replay, 4=Am18 2320x1744 stock geometry, 5=Am20 post-stream DB toggle, 6=Am21 DCM off, 7=Am21 vendor init, 8=Am22 TG bus8 baseline, 9=Am24 CQ on 104d, 10=Am27 stock reset init, 14=Am31 N full stock config, 15=Am32 O1 consistent enables, 16=Am33 S stock enables with backed statistics writers, 17=Am34 T S plus stock 2320x1744 input and stock TG words, 18=Am35 V T plus LSC with LSCI backed, 19=Am36 W V plus LTM with its RAW table loaded by CQ bursts");
module_param(dm_file, charp, 0000);
module_param(replay_file, charp, 0000);
module_param(init_file,charp,0000);
module_param(image_file_path,charp,0000);
module_param(stats_file,charp,0000);
module_param(z_file,charp,0000);
module_param(snapshot,bool,0400);
module_param(result, int, 0444);
module_param(pinned, bool, 0444);

extern int mt6878_camera_yuv_bind(unsigned int fd, u64 *generation);
extern int mt6878_camera_yuv_acquire(u64 generation);
static int broker_fd = -1;
module_param(broker_fd, int, 0000);
static u64 broker_generation;

/*
 * Stage 105 R3: the approved boot images come from a root-owned list
 * (/etc/cmf-camera/approved-boots, passed by the broker as boot_list) instead
 * of digests compiled into this module. Format, one image per line:
 *   <sha256 of boot_a, 64 hex>  <label>  <capabilities, comma-separated>
 * '#' starts a comment. The probe accepts boot_a only if its digest is listed
 * with the "yuv" capability. No list, or an unreadable one, refuses as before.
 */
static char *boot_list;
module_param(boot_list, charp, 0000);
MODULE_PARM_DESC(boot_list, "R3: root-owned 0600 list of approved boot_a digests");

#define CP12_BOOT_LIST_MAX	SZ_4K

static bool cp12_has_capability(const char *list, const char *wanted)
{
	size_t len = strlen(wanted);

	while (*list) {
		if (!strncmp(list, wanted, len) && (list[len] == ',' || !list[len]))
			return true;
		list = strchrnul(list, ',');
		if (*list)
			list++;
	}
	return false;
}

static int cp12_boot_list_match(const u8 *digest)
{
	char *buf, *cursor, *line;
	struct file *file;
	struct inode *inode;
	loff_t pos = 0, size;
	ssize_t got;
	int ret = -EXDEV;

	if (!boot_list || boot_list[0] != '/' || !uid_eq(current_fsuid(), GLOBAL_ROOT_UID))
		return -EACCES;
	file = filp_open(boot_list, O_RDONLY | O_NOFOLLOW | O_NONBLOCK, 0);
	if (IS_ERR(file))
		return PTR_ERR(file);
	inode = file_inode(file);
	size = i_size_read(inode);
	if (!S_ISREG(inode->i_mode) || !uid_eq(inode->i_uid, GLOBAL_ROOT_UID) ||
	    (inode->i_mode & 0077) || size <= 0 || size > CP12_BOOT_LIST_MAX) {
		ret = -EACCES;
		goto close;
	}
	buf = kzalloc(size + 1, GFP_KERNEL);
	if (!buf) {
		ret = -ENOMEM;
		goto close;
	}
	got = kernel_read(file, buf, size, &pos);
	if (got != size) {
		ret = got < 0 ? got : -EIO;
		goto free;
	}
	cursor = buf;
	while ((line = strsep(&cursor, "\n"))) {
		char *hex, *label, *caps;
		u8 listed[SHA256_DIGEST_SIZE];

		line = skip_spaces(line);
		if (!*line || *line == '#')
			continue;
		hex = strsep(&line, " \t");
		line = line ? skip_spaces(line) : NULL;
		label = line ? strsep(&line, " \t") : NULL;
		line = line ? skip_spaces(line) : NULL;
		caps = line ? strsep(&line, " \t#") : NULL;
		if (!hex || strlen(hex) != 2 * SHA256_DIGEST_SIZE ||
		    hex2bin(listed, hex, SHA256_DIGEST_SIZE) || !label || !*label ||
		    !caps || !*caps)
			continue;
		if (!memcmp(listed, digest, SHA256_DIGEST_SIZE) &&
		    cp12_has_capability(caps, "yuv")) {
			pr_info("cp12 boot approved by list: %s\n", label);
			ret = 0;
			break;
		}
	}
free:
	kfree(buf);
close:
	fput(file);
	return ret;
}

static int cp12_boot_approved(void)
{
	struct sha256_ctx hash;
	u8 digest[SHA256_DIGEST_SIZE], *chunk;
	const char *path = "/dev/disk/by-partlabel/boot_a";
	struct file *file;
	loff_t pos = 0;
	ssize_t got;
	int ret = -EXDEV;

	file = bdev_file_open_by_path(path, BLK_OPEN_READ, NULL, NULL);
	if (IS_ERR(file))
		return PTR_ERR(file);
	if (bdev_nr_bytes(file_bdev(file)) != SZ_64M)
		goto close;
	chunk = kmalloc(SZ_16K, GFP_KERNEL);
	if (!chunk) {
		ret = -ENOMEM;
		goto close;
	}
	sha256_init(&hash);
	while (pos < SZ_64M) {
		got = kernel_read(file, chunk, SZ_16K, &pos);
		if (got <= 0 || pos > SZ_64M) {
			ret = got < 0 ? got : -EIO;
			goto free;
		}
		sha256_update(&hash, chunk, got);
		cond_resched();
	}
	sha256_final(&hash, digest);
	ret = cp12_boot_list_match(digest);
free:
	kfree(chunk);
close:
	fput(file);
	return ret;
}

static bool resource_matches(struct device_node *node, unsigned int i, u32 start, u32 size)
{
	struct resource r;

	return node && !of_address_to_resource(node, i, &r) &&
	       r.start == start && resource_size(&r) == size;
}

static bool domain_matches(struct device_node *node, int index, unsigned int id)
{
	struct of_phandle_args spec;
	bool match;

	if (index < 0 || of_parse_phandle_with_args(node, "power-domains",
						  "#power-domain-cells", index, &spec))
		return false;
	match = spec.args_count == 1 && spec.args[0] == id &&
		of_device_is_compatible(spec.np, "mediatek,mt6878-camera-power-controller");
	of_node_put(spec.np);
	return match;
}

static int cp9_domain_get(struct device_node *node, const char *name, unsigned int index,
			  struct platform_device **pdev, struct device **pd)
{
	int ret;

	*pdev = platform_device_alloc(name, PLATFORM_DEVID_NONE);
	if (!*pdev)
		return -ENOMEM;
	(*pdev)->dev.of_node = of_node_get(node);
	ret = dev_set_name(&(*pdev)->dev, "%s", name);
	if (ret)
		return ret;
	*pd = dev_pm_domain_attach_by_id(&(*pdev)->dev, index);
	if (IS_ERR_OR_NULL(*pd)) {
		ret = *pd ? PTR_ERR(*pd) : -ENODEV;
		*pd = NULL;
		return ret;
	}
	return 0;
}

static int cp9_get_sensor(struct cp9_hw *h, struct device_node *rx)
{
	struct device_node *endpoint, *remote;

	endpoint = of_graph_get_next_endpoint(rx, NULL);
	if (!endpoint)
		return -ENODEV;
	remote = of_graph_get_remote_port_parent(endpoint);
	of_node_put(endpoint);
	if (!remote)
		return -ENODEV;
	h->sensor = i2c_find_device_by_fwnode(of_fwnode_handle(remote));
	of_node_put(remote);
	if (!h->sensor)
		return -EPROBE_DEFER;
	h->sensor_op = symbol_get(gc16b3c_warm_capture);
	if (!h->sensor_op)
		return -ENOENT;
	if (h->probe.stock_geometry || h->probe.stock_input) {
		h->sensor_preview = symbol_get(gc16b3c_warm_prepare_preview);
		if (!h->sensor_preview)
			return -ENOENT;
	}
	return 0;
}

static int cp9_get_pool(struct cp9_hw *h)
{
	struct device_node *camera, *pool;
	int ret = -EINVAL;

	camera = of_find_compatible_node(NULL, NULL, "nothing,cmf-mt6878-camsv-e");
	if (!resource_matches(camera, 0, 0x1a104000, SZ_4K))
		goto put_camera;
	pool = of_parse_phandle(camera, "memory-region", 0);
	if (resource_matches(pool, 0, POOL_BASE, POOL_BYTES) &&
	    of_property_present(pool, "no-map") && !of_property_present(pool, "reusable")) {
		h->pool = ioremap_wc(POOL_BASE, POOL_BYTES);
		h->scratch = kmalloc(SZ_4K, GFP_KERNEL);
		h->image = kvmalloc(CP12_NV21_BYTES, GFP_KERNEL);
		ret = h->pool && h->scratch && h->image ? 0 : -ENOMEM;
	}
	of_node_put(pool);
put_camera:
	of_node_put(camera);
	return ret;
}

static const struct {
	u32 address;
	u32 size;
} windows[] = {
	[RAW_OUTER] = { 0x1a030000, CP12_BANK_BYTES },
	[RAW_INNER] = { 0x1a038000, CP12_BANK_BYTES },
	[RMS_OUTER] = { 0x1a040000, CP12_BANK_BYTES },
	[RMS_INNER] = { 0x1a048000, 0x6000 },
	[YUV_OUTER] = { 0x1a050000, CP12_BANK_BYTES },
	[YUV_INNER] = { 0x1a058000, CP12_BANK_BYTES },
};

static bool larb_matches(struct device_node *node, unsigned int id, u32 addr)
{
	u32 value;

	return resource_matches(node, 0, addr, SZ_4K) && !of_device_is_available(node) &&
	       of_device_is_compatible(node, "mediatek,mt6878-smi-larb") && domain_matches(node, 0, 14) &&
	       !of_property_read_u32(node, "mediatek,larb-id", &value) && value == id;
}

static int am63_claim_path(struct cp9_hw *h, struct device_node *common1)
{
	struct device_node *common0, *vcore, *vcore0;
	int ret = -EINVAL;

	common0 = of_parse_phandle(h->larb16, "mediatek,smi-supply", 0);
	vcore = of_parse_phandle(common1, "mediatek,smi-supply", 0);
	vcore0 = of_parse_phandle(common0, "mediatek,smi-supply", 0);
	if (!resource_matches(common0, 0, AM60_COMMON0, SZ_4K) ||
	    !resource_matches(vcore, 0, AM60_VCORE, SZ_4K) ||
	    !domain_matches(common0, 0, 13) || !domain_matches(vcore, 0, 10) ||
	    of_device_is_available(common0) || of_device_is_available(vcore) || vcore0 != vcore)
		goto out;

	ret = cp9_domain_get(vcore, "cmf-yuva-probe-vcore-status", 0,
			     &h->vcore_client, &h->pd_vcore);
	if (ret)
		goto out;
	h->common0_status = of_iomap(common0, 0);
	h->common1_status = of_iomap(common1, 0);
	h->vcore_status = of_iomap(vcore, 0);
	h->vcore_gate = ioremap(AM63_VCORE_GATE, sizeof(u32));
	if (!h->common0_status || !h->common1_status || !h->vcore_status || !h->vcore_gate)
		ret = -ENOMEM;
out:
	of_node_put(vcore0);
	of_node_put(vcore);
	of_node_put(common0);
	return ret;
}

static int cp12_claim(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	struct device_node *raw = NULL, *common = NULL, *rx = NULL;
	unsigned int i;
	int index, ret;
	u32 value;

	ret = mt6878_camera_yuv_acquire(broker_generation);
	if (ret)
		return ret;
	h->excluded = true;
	ret = -EINVAL;
	raw = of_find_compatible_node(NULL, NULL, "nothing,cmf-mt6878-rawa");
	if (!raw || of_device_is_available(raw) || of_property_present(raw, "iommus") ||
	    !domain_matches(raw, 0, 14) ||
	    of_property_read_u32(raw, "mediatek,cam-mux", &value) || value != 0x22 ||
	    of_property_read_u32(raw, "mediatek,yuv-larb-port-ids", &value) ||
	    value != MT6878_RAWA_PORT_YUVO)
		goto release_nodes;
	for (i = 0; i < ARRAY_SIZE(windows); i++)
		if (!resource_matches(raw, i, windows[i].address, windows[i].size))
			goto release_nodes;
	h->larb16 = of_parse_phandle(raw, "mediatek,larb", 0);
	h->larb17 = of_parse_phandle(raw, "mediatek,yuv-larb", 0);
	if (!larb_matches(h->larb16, 16, LARB16_BASE) ||
	    !larb_matches(h->larb17, 17, CP12_LARB17))
		goto release_nodes;
	common = of_parse_phandle(h->larb17, "mediatek,smi-supply", 0);
	if (!resource_matches(common, 0, 0x1a006000, SZ_4K) || of_device_is_available(common) ||
	    !of_device_is_compatible(common, "mediatek,mt6878-smi-sub-common") ||
	    !domain_matches(common, 0, 13) ||
	    of_property_read_u32(common, "mediatek,common-id", &value) || value != 19)
		goto release_nodes;
	rx = of_find_compatible_node(NULL, NULL, "mediatek,mt6878-seninf");
	index = rx ? of_property_match_string(rx, "power-domain-names", "csi-rx") : -1;
	if (!resource_matches(rx, 0, RX_BASE, RX_SIZE) ||
	    !resource_matches(rx, 1, 0x11c80000, 0x30000) || !domain_matches(rx, index, 3) ||
	    of_property_read_u32(rx, "mediatek,csi-efuse", &h->trim) || h->trim != 0x7bdcf78e)
		goto release_nodes;
	ret = cp9_get_sensor(h, rx);
	if (ret)
		goto release_nodes;
	ret = cp9_get_pool(h);
	if (ret)
		goto release_nodes;

	ret = -ENOMEM;
	for (i = 0; i < ARRAY_SIZE(windows); i++) {
		h->base[i] = ioremap(windows[i].address, windows[i].size);
		if (!h->base[i])
			goto release_nodes;
	}
	h->base[LARB17] = ioremap(CP12_LARB17, SZ_4K);
	h->base[CAMSYS_MAIN] = ioremap(CP12_CAMSYS_MAIN, SZ_4K);
 if(p->stock_reset) h->base[LARB16]=ioremap(0x1a026000,SZ_4K);
	h->seninf = ioremap(RX_BASE, RX_SIZE);
	if ((p->stock_reset && !h->base[LARB16]) || !h->base[LARB17] || !h->base[CAMSYS_MAIN] || !h->seninf)
		goto release_nodes;
	for (i = 0; i < ARRAY_SIZE(h->pages); i++) {
		h->pages[i] = seninf_port0_pages[i] == RX_BASE ? h->seninf :
			     ioremap(seninf_port0_pages[i], SZ_4K);
		if (!h->pages[i])
			goto release_nodes;
	}
	ret = cp9_domain_get(common, "cmf-yuva-probe-common", 0, &h->common, &h->pd_main);
	ret = ret ?: cp9_domain_get(raw, "cmf-yuva-probe-raw", 0, &h->raw, &h->pd_raw);
	ret = ret ?: cp9_domain_get(rx, "cmf-yuva-probe-csi", index, &h->rx, &h->pd_rx);
	if (!ret && am63_route)
		ret = am63_claim_path(h, common);
release_nodes:
	of_node_put(rx);
	of_node_put(common);
	of_node_put(raw);
	return ret;
}

static const char * const clock_counters[] = {
	"cam_m_larb13", "cam_m_larb14", "cam_m_larb29", "cam_m_cam_mraw",
	"cam_ra_yuv2raw2mm", "cam_ya_larbx", "cam_ya_cam", "cam_ya_camtg",
};

/* CP10-era CCF exposes its actual enable count through this targeted u32. */
static int cp12_clock_count(const char *name, u32 *count)
{
	struct dentry *root, *clock, *file;
	const u32 *value;
	int ret;

	root = debugfs_lookup("clk", NULL);
	if (!root)
		return -ENOENT;
	clock = debugfs_lookup(name, root);
	dput(root);
	if (!clock)
		return -ENOENT;
	file = debugfs_lookup("clk_enable_count", clock);
	dput(clock);
	if (!file)
		return -ENOENT;
	ret = -EAGAIN;
	if (READ_ONCE(file->d_fsdata)) {
		ret = debugfs_file_get(file);
		if (!ret) {
			value = d_inode(file)->i_private;
			if (value)
				*count = READ_ONCE(*value);
			else
				ret = -EFAULT;
			debugfs_file_put(file);
		}
	}
	dput(file);
	return ret;
}

static int cp12_clocks(struct cp9_hw *h, struct device_node *node,
		       const char * const names[], unsigned int count, unsigned int fixed)
{
	unsigned int i;
	int ret;

	for (i = 0; i < count; i++) {
		struct clk *clk;
		unsigned long rate;
		bool on;

		if (h->num_clks == ARRAY_SIZE(h->clks))
			return -EOVERFLOW;
		clk = of_clk_get_by_name(node, names[i]);
		if (IS_ERR(clk))
			return PTR_ERR(clk);
		ret = clk_prepare_enable(clk);
		if (ret) {
			clk_put(clk);
			return ret;
		}
		h->clks[h->num_clks++] = clk;
		rate = clk_get_rate(clk);
		on = __clk_is_enabled(clk);
		pr_info("cp12 clock %s rate=%lu enabled=%u\n", __clk_get_name(clk), rate, on);
		if (!on || !rate || (i < fixed && rate != 312000000))
			return -EIO;
	}
	return 0;
}

static int cp12_verify_clocks(struct cp9_hw *h)
{
	unsigned int i, j;

	if (!pm_runtime_active(h->pd_main) || !dev_pm_genpd_is_on(h->pd_main) ||
	    !pm_runtime_active(h->pd_raw) || !dev_pm_genpd_is_on(h->pd_raw) ||
	    !pm_runtime_active(h->pd_rx) || !dev_pm_genpd_is_on(h->pd_rx))
		return -EHOSTDOWN;
	for (i = 0; i < ARRAY_SIZE(clock_counters); i++) {
		struct clk *clk;
		unsigned long rate;
		u32 count = 0;
		bool on;
		int ret;

		for (j = 0; j < h->num_clks; j++)
			if (!strcmp(clock_counters[i], __clk_get_name(h->clks[j])))
				break;
		if (j == h->num_clks)
			return -ENOENT;
		clk = h->clks[j];
		ret = cp12_clock_count(clock_counters[i], &count);
		rate = clk_get_rate(clk);
		on = __clk_is_enabled(clk);
		pr_info("cp12 new_clock %s rate=%lu enabled=%u enable_count=%u status=%d\n",
			clock_counters[i], rate, on, count, ret);
		if (ret || !on || !rate || !count)
			return ret ?: -EIO;
	}
	return 0;
}

static int cp12_on(struct device *pd, bool *held, bool start_off)
{
	int ret;

	if (start_off && dev_pm_genpd_is_on(pd))
		return -EBUSY;
	ret = pm_runtime_resume_and_get(pd);
	if (ret < 0)
		return ret;
	*held = true;
	return pm_runtime_active(pd) && dev_pm_genpd_is_on(pd) ? 0 : -EIO;
}

static int am64_apb_enable(struct cp9_hw *h)
{
	u32 before, after;
	int ret;

	if (!dev_pm_genpd_is_on(h->pd_vcore))
		return -EHOSTDOWN;
	ret = cp12_on(h->pd_vcore, &h->power_vcore, false);
	if (ret)
		return ret;
	before = readl(h->vcore_gate);
	if (before == AM63_NO_VCORE || (before & AM63_VCORE_APB)) {
		pr_info("cp12 am64 vote refused gate=%08x\n", before);
		return -EBUSY;
	}

	h->vcore_apb = clk_get(&h->raw->dev, "vcore-apb");
	if (IS_ERR(h->vcore_apb)) {
		ret = PTR_ERR(h->vcore_apb);
		h->vcore_apb = NULL;
		return ret;
	}
	if (!clk_get_rate(h->vcore_apb))
		return -EHOSTDOWN;

	h->vcore_apb_attempted = true;
	ret = clk_prepare_enable(h->vcore_apb);
	h->vcore_apb_voted = !ret;
	after = readl(h->vcore_gate);
	if (!ret && (after != (before | AM63_VCORE_APB) || !__clk_is_enabled(h->vcore_apb)))
		ret = -EIO;
	pr_info("cp12 am64 vote before=%08x after=%08x rate=%lu result=%d\n",
		before, after, clk_get_rate(h->vcore_apb), ret);
	return ret;
}

static int am64_apb_disable(struct cp9_hw *h)
{
	if (h->vcore_apb_attempted) {
		u32 before, after;
		int ret;

		if (!dev_pm_genpd_is_on(h->pd_vcore))
			return -EHOSTDOWN;
		before = readl(h->vcore_gate);
		if (h->vcore_apb_voted) {
			clk_disable_unprepare(h->vcore_apb);
			h->vcore_apb_voted = false;
		}
		after = readl(h->vcore_gate);
		ret = after != AM63_NO_VCORE && !(after & AM63_VCORE_APB) ? 0 : -EIO;
		pr_info("cp12 am64 release before=%08x after=%08x result=%d\n", before, after, ret);
		if (ret)
			return ret;
		h->vcore_apb_attempted = false;
	}
	if (h->vcore_apb) {
		clk_put(h->vcore_apb);
		h->vcore_apb = NULL;
	}
	return 0;
}

static int cp12_enable(struct cp12 *p, enum cp12_stage stage)
{
	static const char * const common_clks[] = { "apb", "smi", "gals0", "gals1", "gals2" };
	static const char * const yuv_clks[] = { "yuva-cam", "yuva-camtg" };
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	int ret;

	pr_info("cp12 enable stage=%u\n", stage);
	switch (stage) {
	case PD13:
		return cp12_on(h->pd_main, &h->power_main, false);
	case PD14:
		return cp12_on(h->pd_raw, &h->power_raw, true);
	case SUB_COMMON1:
		return cp12_clocks(h, h->common->dev.of_node, common_clks, ARRAY_SIZE(common_clks), 0);
	case LARB17_CLOCKS:
		return cp12_clocks(h, h->larb17, larb_clks, ARRAY_SIZE(larb_clks), 0);
	case ENGINE_CLOCKS:
		ret = cp12_clocks(h, h->larb16, larb_clks, ARRAY_SIZE(larb_clks), 0);
		ret = ret ?: cp12_clocks(h, h->raw->dev.of_node, raw_clks, ARRAY_SIZE(raw_clks), 0);
		return ret ?: cp12_clocks(h, h->raw->dev.of_node, yuv_clks, ARRAY_SIZE(yuv_clks), 0);
	case RECEIVER:
		h->rx_clk_start = h->num_clks;
		ret = cp12_on(h->pd_rx, &h->power_rx, false);
		ret = ret ?: cp12_clocks(h, h->rx->dev.of_node, rx_clks, ARRAY_SIZE(rx_clks), 4);
		ret = ret ?: cp12_verify_clocks(h);
		return ret ?: (am64_apb_vote ? am64_apb_enable(h) : 0);
	}
	return -EINVAL;
}

static void cp9_release_clocks(struct cp9_hw *h, unsigned int keep)
{
	while (h->num_clks > keep) {
		struct clk *clk = h->clks[--h->num_clks];

		clk_disable_unprepare(clk);
		clk_put(clk);
	}
}

static int cp9_domain_put(struct device *pd, bool power, bool prove_off)
{
	int ret = 0;

	if (!pd)
		return 0;
	if (power) {
		ret = pm_runtime_put_sync_suspend(pd);
		if (ret < 0)
			return ret;
		if (!pm_runtime_status_suspended(pd) || (prove_off && dev_pm_genpd_is_on(pd)))
			return -EIO;
	}
	get_device(pd);
	dev_pm_domain_detach(pd, false);
	ret = device_is_registered(pd) ? -EBUSY : 0;
	put_device(pd);
	return ret;
}

static int cp12_drop(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	unsigned int i;
	int ret;

	ret = am64_apb_disable(h);
	if (ret)
		goto uncertain;
	if (h->power_rx)
		cp9_release_clocks(h, h->rx_clk_start);
	ret = cp9_domain_put(h->pd_rx, h->power_rx, false);
	if (ret)
		goto uncertain;
	cp9_release_clocks(h, 0);
	ret = cp9_domain_put(h->pd_raw, h->power_raw, true);
	if (ret)
		goto uncertain;
	ret = cp9_domain_put(h->pd_main, h->power_main, false);
	if (ret)
		goto uncertain;
	ret = cp9_domain_put(h->pd_vcore, h->power_vcore, false);
	if (ret)
		goto uncertain;
	if (h->vcore_client)
		platform_device_put(h->vcore_client);
	if (h->vcore_gate)
		iounmap(h->vcore_gate);
	if (h->vcore_status)
		iounmap(h->vcore_status);
	if (h->common1_status)
		iounmap(h->common1_status);
	if (h->common0_status)
		iounmap(h->common0_status);
	for (i = 0; i < ARRAY_SIZE(h->pages); i++)
		if (h->pages[i] && h->pages[i] != h->seninf)
			iounmap(h->pages[i]);
	if (h->seninf)
		iounmap(h->seninf);
	for (i = 0; i < ARRAY_SIZE(h->base); i++)
		if (h->base[i])
			iounmap(h->base[i]);
	if (h->pool)
		iounmap(h->pool);
	kfree(h->scratch);
	if (h->sensor_preview)
		symbol_put(gc16b3c_warm_prepare_preview);
	if (h->sensor_op)
		symbol_put(gc16b3c_warm_capture);
	if (h->sensor)
		put_device(&h->sensor->dev);
	if (h->rx)
		platform_device_put(h->rx);
	if (h->raw)
		platform_device_put(h->raw);
	if (h->common)
		platform_device_put(h->common);
	of_node_put(h->larb16);
	of_node_put(h->larb17);
	if (h->excluded)
		mt6878_camera_rawa_release();
 if(h->cq_map) symbol_put(mt6878_disp_iommu_rawa_cq_map);
 if(h->stats_map) symbol_put(mt6878_disp_iommu_rawa_stats_map);
 h->cq_map = NULL;
 h->stats_map = NULL;
	return 0;

uncertain:
	h->release_uncertain = true;
	__module_get(THIS_MODULE);
	return ret;
}

static bool cp12_bank_live(struct cp12 *p, enum cp12_bank bank, u16 off)
{
	if (off % 4 || bank > LARB16)
		return false;
	if(bank==LARB16) return p->stock_reset && p->power_verified &&
   (off==0x70 || (off>=0x380 && off<=0x3fc));
 if(bank==LARB17 && p->stock_reset && p->power_verified &&
    (off==0x70 || (off>=0x380 && off<=0x3fc))) return true;
 if (bank == LARB17)
		return p->power_verified && (off == CP12_PORT || off == CP12_OSTD || off == CP12_INT_OSTD);
	if (bank == CAMSYS_MAIN)
		return p->power_verified && off < 0x400;
	if (off >= windows[bank].size)
		return false;
	if (bank <= RAW_INNER)
		return p->raw_ready;
	return p->power_verified;
}

static u32 cp12_mmio_read(struct cp12 *p, enum cp12_bank bank, u16 off)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	unsigned int i;

	if (p->larb_capture && p->stock_reset && p->power_verified &&
	    (bank == LARB16 || bank == LARB17)) {
		for (i = 0; i < ARRAY_SIZE(cp12_larb_capture_offsets); i++) {
			if (off == cp12_larb_capture_offsets[i])
				return readl(h->base[bank] + off);
		}
	}

	if (WARN_ON_ONCE(!cp12_bank_live(p, bank, off)))
		return 0;
 if(p->per_frame_cq && READ_ONCE(h->sof.sof_registered) && bank==RAW_OUTER) {
  if(off==CP12_RAW_INT) return atomic_xchg(&h->sof.sof_status,0);
  if(off==0x154) return atomic_xchg(&h->sof.sof_cq_status,0);
 }
	return readl(h->base[bank] + off);
}

static int cp12_mmio_write(struct cp12 *p, enum cp12_bank bank, u16 off, u32 value)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	if(p->stock_reset && p->reset_window && cp12_bank_live(p,bank,off) &&
    ((bank==RAW_INNER && off==0x14) ||
     ((bank==LARB16 || bank==LARB17) && (off==0x70 || (off>=0x380 && off<=0x3fc))) ||
     (bank==CAMSYS_MAIN && (off==0xd4 || off==0xd8)))) {
  writel(value,h->base[bank]+off);return 0;
 }
 if (!cp12_bank_live(p, bank, off) ||
	    (bank != RAW_OUTER && bank != RMS_OUTER && bank != YUV_OUTER &&
	     !(bank == CAMSYS_MAIN && (cp12_halt_ok(off) || (p->priority_variant && off==0x328)))))
		return -EPERM;
	writel(value, h->base[bank] + off);
	return 0;
}

static int cp12_fill(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	memset_io(h->pool, FILL, POOL_BYTES);
	mb();
	p->filled = true;
	return readb(h->pool + POOL_OFFSET) == FILL &&
	       readb(h->pool + POOL_OFFSET + CP12_NV21_BYTES - 1) == FILL ? 0 : -EIO;
}

static bool cp12_sentinel(struct cp9_hw *h, unsigned int start, unsigned int end)
{
	while (start < end) {
		unsigned int bytes = min_t(unsigned int, SZ_4K, end - start);

		memcpy_fromio(h->scratch, h->pool + start, bytes);
		if (memchr_inv(h->scratch, FILL, bytes))
			return false;
		start += bytes;
		cond_resched();
	}
	return true;
}

static int cp12_cq_publish(struct cp12 *p,const struct am23_blob *blob)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 if(!p->cq_mapped || !p->armed || p->cq_iova!=AM23_CQ_IOVA || p->cq_bytes!=AM23_CQ_MAP_BYTES) return -EPERM;
 memcpy_toio(h->pool+AM23_CQ_POOL_OFFSET,blob,sizeof(*blob));
 wmb(); /* WC carveout publication completes before CQ base/trigger MMIO. */
 return 0;
}
static int cp12_cq_integrity(struct cp12 *p,const struct am23_blob *blob)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 unsigned int off;
 if(!p->cq_mapped) return -EPERM;
 mb();
 for(off=0;off<sizeof(*blob);off+=SZ_4K) {
  memcpy_fromio(h->scratch,h->pool+AM23_CQ_POOL_OFFSET+off,SZ_4K);
  if(memcmp(h->scratch,blob->bytes+off,SZ_4K)) return -EUCLEAN;
 }
 return 0;
}

static int cp12_inspect(struct cp12 *p, bool may_have_frame)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	bool lead, tail, slot_tail, gap, uv_end;
	unsigned int row;

	mb();
	lead = cp12_sentinel(h, 0, POOL_OFFSET);
	gap = cp12_sentinel(h, POOL_OFFSET + CP12_NV21_STRIDE * CP12_NV21_HEIGHT,
			    POOL_OFFSET + CP12_NV21_UV_OFFSET);
	uv_end = cp12_sentinel(h, POOL_OFFSET + CP12_NV21_UV_OFFSET +
			       CP12_NV21_STRIDE * (CP12_NV21_HEIGHT / 2), POOL_OFFSET + CP12_NV21_BYTES);
	slot_tail = cp12_sentinel(h, POOL_OFFSET + CP12_NV21_BYTES, POOL_OFFSET + SLOT_BYTES);
	if(p->stats && p->cq_mapped) {
  unsigned int i;
  tail=cp12_sentinel(h,POOL_OFFSET+SLOT_BYTES,AM23_CQ_POOL_OFFSET) &&
       cp12_sentinel(h,AM23_CQ_POOL_OFFSET+AM23_CQ_BLOB_BYTES,AM33_STATS_POOL_OFFSET) &&
       cp12_sentinel(h,AM33_STATS_POOL_OFFSET+AM33_STATS_BYTES,POOL_BYTES);
  /* Each writer may fill its stock extent; the rest of its slot is a canary. */
  for(i=0;i<AM33_STATS_DMAS;i++) {
   unsigned int base=AM33_STATS_POOL_OFFSET+cp12_stats_off(p,i),extent=am33_extent(p->stats_words+i*AM33_STATS_WORDS),off,written=0;
   bool canary=cp12_sentinel(h,base+extent,AM33_STATS_POOL_OFFSET+cp12_stats_end(p,i));
   for(off=0;off<extent;off+=SZ_4K) {
    unsigned int n=min_t(unsigned int,SZ_4K,extent-off),k;
    memcpy_fromio(h->scratch,h->pool+base+off,n);
    for(k=0;k<n;k++) written+=h->scratch[k]!=FILL;
    cond_resched();
   }
   pr_info("cp12 am33 stats dma=%s extent=%u written_bytes=%u canary=%u\n",am33_dma_name[i],extent,written,canary);
   tail=tail && canary;
  }
  if(p->imgo) {
   /* Am41 Q: IMGO may fill its 128-row extent; the rest of slot 7 is a canary. */
   unsigned int base=AM33_STATS_POOL_OFFSET+cp12_imgo_off(p),off,written=0,rows=0,r;
   const unsigned int extent=cp12_imgo_extent(p),row=cp12_imgo_row(p),stride=cp12_imgo_stride(p),nrows=cp12_imgo_rows(p);
   bool canary=cp12_sentinel(h,base+extent,AM33_STATS_POOL_OFFSET+(AM35_LSCI_SLOT+1)*AM33_STATS_SLOT);
   for(off=0;off<extent;off+=SZ_4K) {
    unsigned int n=min_t(unsigned int,SZ_4K,extent-off),k;
    memcpy_fromio(h->scratch,h->pool+base+off,n);
    for(k=0;k<n;k++) written+=h->scratch[k]!=FILL;
    cond_resched();
   }
   for(r=0;r<nrows;r++) {
    unsigned int k, done, changed = 0;
    /* Am55 rows exceed the 4 KiB scratch buffer: read each row in chunks. */
    for (done = 0; done < row; done += SZ_4K) {
     unsigned int n = min_t(unsigned int, SZ_4K, row - done);
     memcpy_fromio(h->scratch, h->pool + base + r * stride + done, n);
     for (k = 0; k < n; k++)
      changed += h->scratch[k] != FILL;
    }
    rows += changed != 0;
    if (p->q2_trace && (!p->imgo_full || changed != row || r % 64 == 0 || r + 1 == nrows))
     pr_info("cp12 am43 row=%u payload_changed=%u\n", r, changed);
   }
   pr_info("cp12 am41 Q imgo written_bytes=%u rows=%u of %u row=%u stride=%u canary=%u err=%08x\n",written,rows,nrows,row,stride,canary,
           cp12_read(p,RAW_OUTER,AM41_IMGO_ERR));
   tail=tail && canary;
  }
  if(p->lsci) {
   /* Am35 V: LSCI only reads; its whole slot must still hold the fill pattern. */
   bool intact=cp12_sentinel(h,AM33_STATS_POOL_OFFSET+AM35_LSCI_SLOT*AM33_STATS_SLOT,AM33_STATS_POOL_OFFSET+(AM35_LSCI_SLOT+1)*AM33_STATS_SLOT);
   pr_info("cp12 am35 V lsci table_slot_intact=%u lsci_dma_err=%08x\n",intact,cp12_read(p,RAW_OUTER,AM35_LSCI_BASE+0x34));
   tail=tail && intact;
  }
 } else if(p->cq_path && p->cq_mapped) {
  tail=cp12_sentinel(h,POOL_OFFSET+SLOT_BYTES,AM23_CQ_POOL_OFFSET) &&
       cp12_sentinel(h,AM23_CQ_POOL_OFFSET+AM23_CQ_BLOB_BYTES,POOL_BYTES);

 } else {
  tail = cp12_sentinel(h, POOL_OFFSET + SLOT_BYTES, POOL_BYTES);
 }
	p->y_rows = 0;
	p->uv_rows = 0;
	memcpy_fromio(h->image, h->pool + POOL_OFFSET, CP12_NV21_BYTES);
	for (row = 0; row < CP12_NV21_HEIGHT; row++)
		p->y_rows += !!memchr_inv(h->image + row * CP12_NV21_STRIDE, FILL, CP12_NV21_WIDTH);
	for (row = 0; row < CP12_NV21_HEIGHT / 2; row++)
		p->uv_rows += !!memchr_inv(h->image + CP12_NV21_UV_OFFSET + row * CP12_NV21_STRIDE,
					 FILL, CP12_NV21_WIDTH);
	pr_info("cp12 memory y_rows=%u uv_rows=%u prefix=%u gap=%u uv_end=%u slot_tail=%u suffix=%u\n",
		p->y_rows, p->uv_rows, lead, gap, uv_end, slot_tail, tail);
	if ((p->cq_path && p->cq_done && cp12_cq_integrity(p,&h->cq_blob)) ||
     !lead || !tail || !slot_tail || !gap || !uv_end ||
	    (!may_have_frame && memchr_inv(h->image, FILL, CP12_NV21_BYTES)))
		return -EUCLEAN;
	return 0;
}

static void cp12_owner_stop(void *data)
{
	struct cp9_hw *h = data;

	atomic_inc(&h->fault);
}

static bool cp12_faulted(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	return atomic_read(&h->fault) != 0;
}

static int cp12_map(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	if(p->stats) {
  dma_addr_t slots[3];
  int ret=h->stats_map(&h->raw->dev,THIS_MODULE,cp12_owner_stop,h,&h->cookie,slots);
  if(ret) return ret;
  p->iova=slots[0]; p->cq_iova=slots[1]; p->cq_bytes=AM23_CQ_MAP_BYTES; p->cq_mapped=true;
  p->stats_iova=slots[2];
  return slots[1]==AM23_CQ_IOVA && slots[2]==AM33_STATS_IOVA ? 0 : -EUCLEAN;
 }
	if(p->cq_path) {
  dma_addr_t slots[2];
  int ret=h->cq_map(&h->raw->dev,THIS_MODULE,cp12_owner_stop,h,&h->cookie,slots);
  if(ret) return ret;
  p->iova=slots[0]; p->cq_iova=slots[1]; p->cq_bytes=AM23_CQ_MAP_BYTES; p->cq_mapped=true;
  return slots[1]==AM23_CQ_IOVA ? 0 : -EUCLEAN;
 }
 return mt6878_disp_iommu_rawa_map(&h->raw->dev, THIS_MODULE, MT6878_RAWA_PORT_YUVO,
					cp12_owner_stop, h, &h->cookie, &p->iova);
}

static int cp12_arm(struct cp12 *p, int (*admit)(void *))
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	return mt6878_disp_iommu_camera_arm(&h->raw->dev, h->cookie, admit, p);
}

static int cp12_unmap(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	u32 before = readl(h->base[LARB17] + CP12_PORT);
	int ret = mt6878_disp_iommu_camera_unmap(&h->raw->dev, h->cookie, true);

	pr_info("cp12 unmap port_before=%08x port_after=%08x result=%d\n",
		before, readl(h->base[LARB17] + CP12_PORT), ret);
	if (!ret) {
		p->cq_mapped = false;
		/* DMA is unmapped, and the camera exclusion still owns the slot. */
		if (h->imgo_payload && p->vf_attempted && p->am52_done &&
		    !p->dbg_mux_dirty && !cp12_faulted(p)) {
			unsigned int offset = AM33_STATS_POOL_OFFSET + cp12_imgo_off(p);

			BUILD_BUG_ON(AM54_PAYLOAD_BYTES > AM41_IMGO_EXTENT || AM54_PAYLOAD_BYTES > AM55_IMGO_EXTENT);
			BUILD_BUG_ON(AM55_IMGO_EXTENT + AM33_STATS_CANARY > AM33_STATS_SLOT);
			BUILD_BUG_ON(AM54_PAYLOAD_BYTES > AM56_IMGO_EXTENT || AM56_IMGO_EXTENT + AM33_STATS_CANARY > AM33_STATS_SLOT);
			mb();
			BUILD_BUG_ON(AM57_IMGO_EXTENT + AM33_STATS_CANARY > (8U - AM57_IMGO_SLOT) * AM33_STATS_SLOT);
			BUILD_BUG_ON(AM57_FHO_OFF + SZ_4K > AM57_IMGO_SLOT * AM33_STATS_SLOT);
			memcpy_fromio(h->imgo_payload, h->pool + offset, cp12_payload_bytes(p));
			h->imgo_payload_ready = true;
		}
	}
	return ret;
}

static u32 cp9_hw_read_seninf(struct cp9 *p, u32 offset)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, core);

	return readl(h->seninf + offset);
}

static void cp9_hw_write_seninf(struct cp9 *p, u32 offset, u32 value)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, core);

	writel(value, h->seninf + offset);
}

static const struct cp9_route_io cp9_hw_route_io = {
	.read = cp9_hw_read_seninf,
	.write = cp9_hw_write_seninf,
};

static int cp9_route_on(struct cp9_hw *h)
{
	struct seninf_port0_failure failure = { };
	struct seninf_port0_trace phy = {
		.words = h->phy_words, .capacity = ARRAY_SIZE(h->phy_words),
	};
	unsigned int i;
	int ret;

	cp9_seninf_capture(&h->core, &h->route_snapshot, cp9_hw_read_seninf);
	ret = cp9_seninf_idle(&h->core, &h->route_snapshot);
	if (ret)
		return ret;
	pr_info("seninf_route phase=admitted mux6=0x%08x pcsr34=0x%08x\n",
		h->route_snapshot.mux[CMF_RAW_MUX_INDEX], h->route_snapshot.pcsr[34]);
	cp9_seninf_log(&h->route_snapshot);

	cp9_save_route(&h->core, &cp9_hw_route_io, &h->route_snapshot, h->saved_route);

	h->phy_started = true;
	ret = seninf_port0_run_ops_report(&h->rx->dev, h->pages, seninf_port0_setup,
					  ARRAY_SIZE(seninf_port0_setup), false, h->trim, &phy);
	if (ret) {
		for (i = 0; i < phy.count; i++) {
			const struct seninf_port0_failure *word = &phy.words[i];

			cp9_pixel_word(word->address, word->value, word->expected, word->mask);
		}
		return cp9_pixel_fail(&h->core, "seninf-phy-setup", phy.first.address, ret);
	}
	ret = seninf_port0_check_idle_mac_report(&h->rx->dev, h->pages, &failure);
	if (ret)
		return cp9_pixel_bad_word(&h->core, "seninf-mac-idle", failure.address,
					  failure.value, failure.expected, failure.mask, ret);

	if (variant == AM15_B || variant == AM15_C) {
		ret = am15_csi_program(&h->core, &cp9_hw_route_io, &h->csi);
		if (ret)
			return ret;
	}
	h->route_changed = true;
	ret = am15_route_program(&h->core, &cp9_hw_route_io, h->saved_route,
				 variant >= AM16_D ? AM15_A : variant, h->probe.stock_geometry || h->probe.stock_input);
	if (!ret)
		pr_info("seninf_route phase=programmed mux6=0x%08x pcsr34=0x%08x\n",
			readl(h->seninf + MUX6), readl(h->seninf + PCSR34));
	return ret;
}

static int cp9_route_off(struct cp9_hw *h)
{
	unsigned int i;
	int ret = 0, err;
	u32 mux6, pcsr34;

	if (h->route_changed) {
		ret = cp9_restore_route(&h->core, &cp9_hw_route_io, h->saved_route,
					h->route_snapshot.mux[CMF_RAW_MUX_INDEX]);
		mux6 = readl(h->seninf + MUX6);
		pcsr34 = readl(h->seninf + PCSR34);
		pr_info("seninf_route phase=restored mux6=0x%08x expected_mux6=0x%08x pcsr34=0x%08x expected_pcsr34=0x%08x result=%d\n",
			mux6, h->route_snapshot.mux[CMF_RAW_MUX_INDEX], pcsr34, PCSR_RESET_WORD, ret);
	}
	err = am15_csi_restore(&h->core, &cp9_hw_route_io, &h->csi);
	ret = ret ?: err;
	if (h->phy_started) {
		err = seninf_port0_run_ops(&h->rx->dev, h->pages, seninf_port0_shutdown,
					   ARRAY_SIZE(seninf_port0_shutdown), true, h->trim);
		cp9_teardown_status(&h->core, "receiver-phy-off", err);
		ret = ret ?: err;
		if (h->route_changed) {
			err = am15_route_restore_check(&h->core, &cp9_hw_route_io,
						       h->saved_route,
					       variant >= AM16_D ? AM15_A : variant,
					       h->probe.stock_geometry || h->probe.stock_input);
			ret = ret ?: err;
		}
		for (i = 0; i < ARRAY_SIZE(camsv_route); i++) {
			u32 off = camsv_route[i];

			err = cp9_teardown_word(&h->core, "camsv-route-restore", RX_BASE + off,
						readl(h->seninf + off),
						h->route_snapshot.camsv[i], U32_MAX);
			ret = ret ?: err;
		}
	}
	return ret;
}

/* Node controls persist across stream restarts. Only the capture worker calls
 * into the sensor, with the client device locked for the warm session. */
static struct v4l2_ctrl_handler am76_controls;
enum { AE_MODE, AE_LINES, AE_GAIN, AE_COUNT };
static struct v4l2_ctrl *ae_ctrls[AE_COUNT];
/* Protected by am76_controls.lock. Volatile reads and the switch to manual
 * see the most recent automatic settings. */
static int ae_lines, ae_gain;

static int am77_mode_change(struct v4l2_ctrl *ctrl)
{
	if (ctrl->val == V4L2_EXPOSURE_AUTO && ctrl->cur.val != ctrl->val) {
		ae_lines = ae_ctrls[AE_LINES]->cur.val;
		ae_gain = ae_ctrls[AE_GAIN]->cur.val;
	}
	return 0;
}

static int am77_read_auto(struct v4l2_ctrl *ctrl)
{
	ae_ctrls[AE_LINES]->val = ae_lines;
	ae_ctrls[AE_GAIN]->val = ae_gain;
	return 0;
}

static const struct v4l2_ctrl_ops am77_ctrl_ops = {
	.s_ctrl = am77_mode_change,
	.g_volatile_ctrl = am77_read_auto,
};

/* Adjust the exposure product by at most one stop per sensor kick. Keep
 * gain at unity until the available integration time has been used. */
static void am77_meter(unsigned int y)
{
	const unsigned int target = 80;
	unsigned int product = ae_lines * ae_gain;
	unsigned int requested;

	if (y >= target - 6 && y <= target + 6)
		return;
	requested = div_u64((u64)product * target, max(y, 1U));
	requested = clamp(requested, product / 2, product * 2);
	ae_lines = clamp_t(int, DIV_ROUND_CLOSEST(requested, 2048U) * 2, 4, 3648);
	ae_gain = clamp_t(int, DIV_ROUND_CLOSEST(requested, ae_lines), 1024, 16384);
}

static int am76_cache_sensor_controls(struct cp9_hw *h, bool meter)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(h->sensor);
	struct v4l2_ctrl *exposure, *gain;
	int lines, gain_value, ret;

	if (!sd || !sd->ctrl_handler)
		return -ENODEV;
	exposure = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_EXPOSURE);
	gain = v4l2_ctrl_find(sd->ctrl_handler, V4L2_CID_ANALOGUE_GAIN);
	if (!exposure || !gain)
		return -ENODEV;
	mutex_lock(am76_controls.lock);
	if (ae_ctrls[AE_MODE]->cur.val == V4L2_EXPOSURE_AUTO) {
		if (meter && h->luma_valid) {
			unsigned int y = DIV_ROUND_CLOSEST(h->luma_q8, 256);

			am77_meter(y);
			pr_info("am77 ae y=%u lines=%d gain=%d\n", y, ae_lines, ae_gain);
		}
		lines = ae_lines;
		gain_value = ae_gain;
	} else {
		lines = ae_ctrls[AE_LINES]->cur.val;
		gain_value = ae_ctrls[AE_GAIN]->cur.val;
	}
	mutex_unlock(am76_controls.lock);

	mutex_lock(sd->ctrl_handler->lock);
	ret = __v4l2_ctrl_s_ctrl(exposure, lines);
	if (!ret)
		ret = __v4l2_ctrl_s_ctrl(gain, gain_value);
	mutex_unlock(sd->ctrl_handler->lock);
	return ret;
}

static int cp12_sensor(struct cp12 *p, bool on)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	ktime_t started;
	int ret, finish;

	if (on) {
		if (!cp12_healthy(p) || !cp12_tg_off(p))
			return -EIO;
		device_lock(&h->sensor->dev);
		ret = (p->stock_geometry || p->stock_input) ? h->sensor_preview(h->sensor, h) :
			h->sensor_op(h->sensor, h, CMF_SENSOR_PREPARE, NULL);
		if (ret) {
			device_unlock(&h->sensor->dev);
			pr_info("sensor_status operation=prepare i2c_address=0x%02x status=%d expected=0\n",
				h->sensor->addr, ret);
			return cp9_pixel_fail(&h->core, "sensor-prepare", 0, ret);
		}
		h->sensor_owned = true;
		if (!cp12_healthy(p) || !cp12_tg_off(p))
			return -EIO;
		if (p->am73) {
			ret = am76_cache_sensor_controls(h, false);
			if (ret)
				return ret;
		}
		ret = h->sensor_op(h->sensor, h, CMF_SENSOR_STREAM_ON, &started);
		if (ret) {
			pr_info("sensor_status operation=stream-on i2c_address=0x%02x status=%d expected=0\n",
				h->sensor->addr, ret);
			return cp9_pixel_fail(&h->core, "sensor-stream-on", 0, ret);
		}
		return 0;
	}
	if (!h->sensor_owned)
		return 0;
	ret = h->sensor_op(h->sensor, h, CMF_SENSOR_STANDBY, NULL);
	finish = h->sensor_op(h->sensor, h, CMF_SENSOR_FINISH, NULL);
	cp9_teardown_status(&h->core, "sensor-standby", ret);
	cp9_teardown_status(&h->core, "sensor-finish", finish);
	h->sensor_owned = false;
	device_unlock(&h->sensor->dev);
	return ret ?: finish;
}

static int cp12_route(struct cp12 *p, bool on)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	h->core.translated = p->armed;
	if (on && (!cp12_healthy(p) || !cp12_tg_off(p)))
		return -EIO;
	return on ? cp9_route_on(h) : cp9_route_off(h);
}

static void am15_log_pcsr(struct cp12 *p, const char *phase)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	u32 gcsr = cp9_hw_read_seninf(&h->core, AM15_GCSR);
	u32 ctrl = cp9_hw_read_seninf(&h->core, PCSR34);
	u32 opt = cp9_hw_read_seninf(&h->core, PCSR34 + 4);
	u32 tag_vc = cp9_hw_read_seninf(&h->core, AM15_TAG_VC);
	u32 tag_dt = cp9_hw_read_seninf(&h->core, AM15_TAG_DT);
	u32 after = cp9_hw_read_seninf(&h->core, AM15_GCSR);
	const char *bank = gcsr & BIT(7) ? "outer" : "inner";

	/* This aperture exposes only the bank selected by GCSR bit 7. */
	if ((gcsr ^ after) & BIT(7))
		bank = "unstable";
	pr_info("am15 %s gcsr=%08x/%08x pcsr34_bank=%s ctrl=%08x opt=%08x tag_vc=%08x tag_dt=%08x\n",
		phase, gcsr, after, bank, ctrl, opt, tag_vc, tag_dt);
}

static void cp12_pause(struct cp12 *p)
{
	usleep_range(1000, 1500);
}

static void cp12_tight_pause(struct cp12 *p)
{
	cpu_relax();
	if (!(p->tg_samples & 1023))
		cond_resched();
}

static ktime_t cp12_now(struct cp12 *p)
{
	return ktime_get();
}

static int cp12_load_private(const char *path, u32 *words, size_t count, const u8 *expected)
{
	u8 hash[SHA256_DIGEST_SIZE];
	size_t bytes = count * sizeof(__le32);
	struct file *file;
	struct inode *inode;
	__le32 *data;
	ssize_t got;
	loff_t pos = 0;
	unsigned int i;
	int ret = -EINVAL;

	if (!path || path[0] != '/' || !uid_eq(current_fsuid(), GLOBAL_ROOT_UID))
		return -EACCES;
	file = filp_open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK, 0);
	if (IS_ERR(file))
		return PTR_ERR(file);
	inode = file_inode(file);
	if (!S_ISREG(inode->i_mode) || !uid_eq(inode->i_uid, GLOBAL_ROOT_UID) ||
	    (inode->i_mode & 0077) || i_size_read(inode) != bytes)
		goto close;
	data = kmalloc(bytes, GFP_KERNEL);
	if (!data) {
		ret = -ENOMEM;
		goto close;
	}
	got = kernel_read(file, data, bytes, &pos);
	if (got != bytes || i_size_read(inode) != bytes)
		goto free;
	sha256((const u8 *)data, bytes, hash);
	if (expected && memcmp(expected, hash, sizeof(hash))) {
		ret = -EBADMSG;
		goto free;
	}
	for (i = 0; i < count; i++)
		words[i] = le32_to_cpu(data[i]);
	pr_info("cp12 private_sha256=%*phN\n", SHA256_DIGEST_SIZE, hash);
	ret = 0;
free:
	kfree_sensitive(data);
close:
	fput(file);
	return ret;
}

static void cp27_reset_delay(struct cp12 *p)
{
 udelay(50);
}

static int am31_bank_snapshot(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 void __iomem *main,*cg;
 unsigned int b,off,w=0;
 if(!h->snapshot || h->snapshot_done || !p->armed || !cp12_healthy(p)) return -EPERM;
 main=ioremap(CP12_CAMSYS_MAIN,0x500);cg=ioremap(0x1a04f000,0x100);
 if(!main || !cg) {if(main)iounmap(main);if(cg)iounmap(cg);return -ENOMEM;}
 for(b=0;b<ARRAY_SIZE(am31_lengths);b++) {
  void __iomem *base=b<6 ? h->base[b] : b==6 ? main : cg;
  for(off=0;off<am31_lengths[b];off+=4) {
   bool skip=am31_skip(b,off);
   h->snapshot[w++]=skip ? AM31_SKIP : readl_relaxed(base+off);
  }
 }
 iounmap(cg);iounmap(main);
 if(w*4!=AM31_SNAPSHOT_BYTES) return -EINVAL;
 h->snapshot_done=true;
 pr_info("cp12 am31 bank snapshot bytes=%u banks=8 skip_clear=1\n",AM31_SNAPSHOT_BYTES);
 return 0;
}
static int am31_snapshot_save(struct cp9_hw *h)
{
 int ret;
 const char *path=variant==23 ? "/root/cmf-cp12-am41/Q-snapshot.bin" : variant==22 ? "/root/cmf-cp12-am40/Z-snapshot.bin" : variant==20 ? "/root/cmf-cp12-am38x/X-snapshot.bin" : variant==21 ? "/root/cmf-cp12-am38y/Y-snapshot.bin" : variant==19 ? "/root/cmf-cp12-am36/W-snapshot.bin" : variant==18 ? "/root/cmf-cp12-am35/V-snapshot.bin" : variant==17 ? (CMF_RAW_MUX_INDEX==7 ? "/root/cmf-cp12-am34u/U-snapshot.bin" : "/root/cmf-cp12-am34/T-snapshot.bin") : variant==16 ? "/root/cmf-cp12-am33/S-snapshot.bin" : variant==15 ? "/root/cmf-cp12-am32/O1-snapshot.bin" : variant==14 ? "/root/cmf-cp12-am31/N-snapshot.bin" : "/root/cmf-cp12-am31/K-snapshot.bin";
 char scan_path[64];

 if (yuv_credit) {
  snprintf(scan_path, sizeof(scan_path), "%s/Q2Y%s-snapshot.bin", am58_dir(yuv_credit), am58_tag(yuv_credit));
  path = scan_path;
 } else if (imgo_full) {
  path = "/root/cmf-cp12-am64/Q2F-snapshot.bin";
 } else if (imgo_narrow) {
  path = "/root/cmf-cp12-am56/Q2N-snapshot.bin";
 } else if (imgo_wide) {
  path = "/root/cmf-cp12-am55/Q2W-snapshot.bin";
 } else if (imgo_payload) {
  snprintf(scan_path, sizeof(scan_path), AM54_STAGE "/Q2P-f%u-snapshot.bin",
           h->probe.imgo_fmt);
  path = scan_path;
 } else if (dense_trace) {
  path = imgo_off ? "/root/cmf-cp12-am52/RT-snapshot.bin" : "/root/cmf-cp12-am52/Q2T-snapshot.bin";
 } else if (rawi) {
  path = "/root/cmf-cp12-am49/Q9-rawi-snapshot.bin";
 } else if (mod3_disable) {
  snprintf(scan_path, sizeof(scan_path),
    "/root/cmf-cp12-am48/Q9-%08x-snapshot.bin", mod3_disable);
  path = scan_path;
 } else if (imgo_debug) {
  path = "/root/cmf-cp12-am47/Q2D-snapshot.bin";
 } else if (imgo_wfbc) {
  path = "/root/cmf-cp12-am46/Q2F-snapshot.bin";
 } else if (larb_tag) {
  path = "/root/cmf-cp12-am45-r1/Q2L-snapshot.bin";
 } else if (imgo_off) {
  path = "/root/cmf-cp12-am44/R-snapshot.bin";
 } else if (q2_trace) {
  path = "/root/cmf-cp12-am43/Q2-repeat-snapshot.bin";
 } else if (imgo_sel) {
  snprintf(scan_path, sizeof(scan_path), "/root/cmf-cp12-am42/Q%u-snapshot.bin", imgo_sel);
  path = scan_path;
 }
 if(!h->snapshot_done) return -ENODATA;
 ret = cp12_save_private(path, h->snapshot, AM31_SNAPSHOT_BYTES);
 if (!ret)
  pr_info("cp12 am31 private snapshot persisted bytes=%u after_release=1\n", AM31_SNAPSHOT_BYTES);
 return ret;
}

static u32 am38_raw_irq_status(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 return readl(h->base[RAW_OUTER]+CP12_RAW_INT);
}
static u32 am38_cq_irq_status(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 u32 status=readl(h->base[RAW_OUTER]+0x154)|atomic_xchg(&h->sof.sof_cq_pending,0);
 atomic_or(status,&h->sof.sof_cq_status);return status;
}
static int am38_sof_result(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 return atomic_read(&h->sof.sof_error);
}
static int am38_sof_start(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 struct of_phandle_args spec;
 int ret;
 if(!p->per_frame_cq || !p->cq_done || p->cq_inflight || p->vf_attempted || !cp12_healthy(p)) return -EPERM;
 ret=of_irq_parse_one(h->raw->dev.of_node,0,&spec);
 if(ret) return ret;
 ret=spec.args_count==4 && spec.args[0]==0 && spec.args[1]==136 &&
     spec.args[2]==IRQ_TYPE_LEVEL_HIGH && spec.args[3]==0 ? 0 : -EINVAL;
 of_node_put(spec.np);if(ret) return ret;
 h->sof.sof_irq=of_irq_get(h->raw->dev.of_node,0);
 if(h->sof.sof_irq<=0) return h->sof.sof_irq ?: -ENXIO;
 return am29_irq_start(p,&h->sof,h->sof.sof_irq);
}
static int am38_sof_stop(struct cp12 *p)
{
 struct cp9_hw *h=container_of(p,struct cp9_hw,probe);
 return am29_irq_stop(p,&h->sof);
}
static bool am63_vcore_on(struct cp9_hw *h)
{
	h->vcore_last_on = dev_pm_genpd_is_on(h->pd_vcore);
	h->vcore_gate_last = h->vcore_last_on ? readl(h->vcore_gate) : AM63_NO_VCORE;
	return am63_vcore_access(h->vcore_last_on, h->vcore_gate_last);
}

static void am63_route_sample(struct cp12 *p, s64 us)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	unsigned int n = h->route_count;
	struct am63_route_sample *s;

	if (!am63_route || !p->power_verified || !p->armed ||
		    (us < 0 ? n >= AM63_ROUTE_SAMPLES :
	     !am63_sample_due(n, n ? h->route_samples[n - 1].us : 0, us)))
		return;

	s = &h->route_samples[n];
	s->us = us < 0 ? ktime_us_delta(p->ops->now(p), p->q2_start) : us;
	s->larb16 = readl(h->base[LARB16] + CP12_OSTD);
	s->larb17 = readl(h->base[LARB17] + CP12_OSTD);
	s->common0 = readl(h->common0_status + 0x400);
	s->common1 = readl(h->common1_status + 0x408);
	s->vcore_ccu = AM63_NO_VCORE;
	s->vcore_main = AM63_NO_VCORE;
	if (am63_vcore_on(h)) {
		s->vcore_ccu = readl(h->vcore_status + 0x400);
		s->vcore_main = readl(h->vcore_status + 0x404);
	}
	h->route_count++;
}

static void am63_snapshot(struct cp12 *p, const char *sample)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	unsigned int i;
	bool access;

	if (!am63_route || !p->power_verified || !p->armed || !cp12_healthy(p))
		return;

	access = am63_vcore_on(h);
	pr_info("cp12 am63 phase=%s vcore_pd=%u cg_2c=%08x vcore_read=%u\n",
		sample, h->vcore_last_on, h->vcore_gate_last, access);
	am60_read_bank(sample, AM60_COMMON0, h->common0_status);
	am60_read_bank(sample, AM60_COMMON1, h->common1_status);
	if (access)
		am60_read_bank(sample, AM60_VCORE, h->vcore_status);

	if (!strcmp(sample, "poll-end"))
		for (i = 0; i < h->route_count; i++) {
			const struct am63_route_sample *s = &h->route_samples[i];

			pr_info("cp12 am63 us=%lld larb16=%08x larb17=%08x common0_p0=%08x common1_p2=%08x vcore_p0=%08x vcore_p1=%08x\n",
				s->us, s->larb16, s->larb17, s->common0, s->common1,
				s->vcore_ccu, s->vcore_main);
		}
}

/* Am73: four slot-layout frames between the stream and read(). */
#include <media/videobuf2-v4l2.h>
#define AM73_RING 4
#define AM73_Y_BYTES (CP12_NV21_STRIDE * CP12_NV21_HEIGHT)
#define AM73_UV_BYTES (CP12_NV21_STRIDE * (CP12_NV21_HEIGHT / 2))
#define AM73_IMAGE_BYTES (AM73_Y_BYTES + AM73_UV_BYTES)
struct am75_buffer {
	struct vb2_v4l2_buffer vb;
	struct list_head entry;
};
struct am73_dev {
	struct v4l2_device v4l2;
	struct video_device vdev;
	struct mutex lock;
	spinlock_t ring_lock;
	struct list_head pending;
	struct vb2_queue queue;
	struct completion done;
	struct task_struct *thread;
	bool registered, started, ended, summarized;
	int session_ret;
	unsigned int opens, delivered, ring_drops, read_faults, last_seq, seq_gaps, streams;
	bool stopped_by_close;
};
static struct am73_dev am73;

/* The worker publishes CPU copies. The DMA slot stays private to the ISP. */
static struct am75_buffer *am75_take(void)
{
	struct am75_buffer *buf;

	spin_lock(&am73.ring_lock);
	buf = list_first_entry_or_null(&am73.pending, struct am75_buffer, entry);
	if (buf)
		list_del(&buf->entry);
	spin_unlock(&am73.ring_lock);
	return buf;
}

static void am75_publish(struct cp12 *p, const u8 *src, unsigned int frame)
{
	struct am75_buffer *buf = am75_take();
	u8 *dst;

	if (!buf) {
		if (!READ_ONCE(p->am73_stop))
			am73.ring_drops++;
		return;
	}
	dst = vb2_plane_vaddr(&buf->vb.vb2_buf, 0);
	memcpy(dst, src, AM73_Y_BYTES);
	memcpy(dst + AM73_Y_BYTES, src + CP12_NV21_UV_OFFSET, AM73_UV_BYTES);
	vb2_set_plane_payload(&buf->vb.vb2_buf, 0, AM73_IMAGE_BYTES);
	buf->vb.sequence = frame - 1;
	buf->vb.field = V4L2_FIELD_NONE;
	buf->vb.vb2_buf.timestamp = ktime_get_ns();
	if (am73.last_seq && frame != am73.last_seq + 1)
		am73.seq_gaps++;
	am73.last_seq = frame;
	am73.delivered++;
	vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_DONE);
}

/* Am72b: clean+invalidate to PoC by VA (no exported helper in this kernel).
 * The cached alias is never written, so no line is dirty; this only drops
 * lines a prefetch may have pulled in before the writers finished. */
static void am72b_inval(const void *va, size_t len)
{
	size_t line = 4U << ((read_cpuid_cachetype() >> 16) & 0xf);
	unsigned long a = (unsigned long)va & ~(line - 1);
	unsigned long end = (unsigned long)va + len;

	dsb(sy);
	for (; a < end; a += line)
		asm volatile("dc civac, %0" : : "r"(a) : "memory");
	dsb(sy);
}

/* Am70: the writers hold no credit, so the slot is stable while it is copied. */
static int cp12_copy_frame(struct cp12 *p, unsigned int n, u32 *ymean)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	unsigned int t = am68_target(p);
	unsigned int k = n == 1 ? 0 : n == t / 2 ? 1 : n == t ? 2 : 3;
	unsigned int row, col, count = 0;
	u64 sum = 0;
	u8 *dst = h->am70_frames[k];
	if (!dst || !h->pool)
		return -ENOMEM;
	if (h->am72b_slot) {
		u64 t0 = ktime_get_ns(), dt;
		unsigned int off;

		am72b_inval(h->am72b_slot, CP12_NV21_BYTES);
		dt = ktime_get_ns() - t0;
		h->am72b_inval_ns += dt;
		h->am72b_inval_max_ns = max(h->am72b_inval_max_ns, dt);
		memcpy(dst, h->am72b_slot, CP12_NV21_BYTES);
		h->am72b_copies++;
		/* Stale-line check: sample the uncached view. */
		for (off = 0; off < CP12_NV21_BYTES; off += SZ_4K) {
			h->am72b_samples++;
			if (dst[off] != readb(h->pool + POOL_OFFSET + off))
				h->am72b_mismatch++;
		}
	} else {
		memcpy_fromio(dst, h->pool + POOL_OFFSET, CP12_NV21_BYTES);
	}
	for (row = 0; row < CP12_NV21_HEIGHT; row += 8)
		for (col = 0; col < CP12_NV21_WIDTH; col += 8, count++)
			sum += dst[row * CP12_NV21_STRIDE + col];
	*ymean = count ? (u32)div_u64(sum, count) : 0;
	if (p->am73 && n) {
		unsigned int sample = *ymean << 8;

		h->luma_q8 = h->luma_valid ? (3 * h->luma_q8 + sample) / 4 : sample;
		h->luma_valid = true;
		am75_publish(p, dst, n);
	}
	return 0;
}

#define AM72_YUV_INT_EN		0x100
#define AM72_YUV_INT_STATUS	0x104
#define AM72_YUV_INT2_EN	0x110
#define AM72_YUV_INT2_STATUS	0x114
#define AM72_YUV_INT2_STATUSX	0x118
#define AM72_INT_MASK		(BIT(2) | BIT(3)) /* DMA_ERR, SW_ENQUE_ERR; WCLR off */
#define AM72_INT2_MASK		AM65_YUV_WRITER_DONE /* YUVO_R1, YUVBO_R1 done */
#define AM72_STORM		8

/* Reading the masked STATUS words clears them (vendor mtk_irq_yuv). */
static irqreturn_t am72_yuv_irq(int irq, void *data)
{
	struct cp9_hw *h = data;
	void __iomem *y = h->base[YUV_OUTER];
	u32 s1 = readl(y + AM72_YUV_INT_STATUS);
	u32 s2 = readl(y + AM72_YUV_INT2_STATUS);

	h->am72_irqs++;
	if (s2 & AM72_INT2_MASK) {
		h->am72_done_irqs++;
		h->am72_since_done = 0;
		if (!h->am72_statusx_checked) {
			h->am72_statusx_checked = true;
			h->am72_statusx_after = readl(y + AM72_YUV_INT2_STATUSX);
		}
	} else if (++h->am72_since_done > AM72_STORM) {
		/* With EN clear, STATUS is masked and the level line drops. */
		writel(0, y + AM72_YUV_INT2_EN);
		writel(0, y + AM72_YUV_INT_EN);
		h->am72_storms++;
		atomic_cmpxchg(&h->am72_err, 0, -EIO);
	}
	h->am72_seen1 |= s1;
	h->am72_seen2 |= s2;
	atomic_or(s1, &h->am72_int1);
	atomic_or(s2, &h->am72_int2);
	atomic_set(&h->am72_pending, 1);
	wake_up(&h->am72_wq);
	return s1 | s2 ? IRQ_HANDLED : IRQ_NONE;
}

static int am72_yuv_irq_ctl(struct cp12 *p, bool on)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);
	struct of_phandle_args spec;
	u32 en, en2;
	int ret;

	if (!on) {
		if (!h->am72_on)
			return 0;
		ret = cp12_write(p, YUV_OUTER, AM72_YUV_INT2_EN, 0);
		ret = cp12_write(p, YUV_OUTER, AM72_YUV_INT_EN, 0) ?: ret;
		free_irq(h->am72_irq, h);
		h->am72_on = false;
		pr_info("cp12 am72 off irqs=%u done_irqs=%u storms=%u int=%08x int2=%08x statusx_after=%08x status_clears_statusx=%u result=%d\n",
			h->am72_irqs, h->am72_done_irqs, h->am72_storms, h->am72_seen1, h->am72_seen2,
			h->am72_statusx_after,
			h->am72_statusx_checked && !(h->am72_statusx_after & AM72_INT2_MASK), ret);
		return ret;
	}
	if (h->am72_on)
		return -EBUSY;
	ret = of_irq_parse_one(h->raw->dev.of_node, 1, &spec);
	if (ret)
		return ret;
	ret = spec.args_count == 4 && spec.args[0] == 0 && spec.args[1] == 137 &&
	      spec.args[2] == IRQ_TYPE_LEVEL_HIGH && spec.args[3] == 0 ? 0 : -EINVAL;
	of_node_put(spec.np);
	if (ret)
		return ret;
	h->am72_irq = of_irq_get(h->raw->dev.of_node, 1);
	if (h->am72_irq <= 0)
		return h->am72_irq ?: -ENXIO;
	/* No unmanaged YUV interrupt sources; clear anything stale while VF is off. */
	if (cp12_read(p, YUV_OUTER, AM72_YUV_INT_EN) || cp12_read(p, YUV_OUTER, AM72_YUV_INT2_EN))
		return -EBUSY;
	(void)cp12_read(p, YUV_OUTER, AM72_YUV_INT_STATUS);
	(void)cp12_read(p, YUV_OUTER, AM72_YUV_INT2_STATUS);
	atomic_set(&h->am72_int1, 0);
	atomic_set(&h->am72_int2, 0);
	atomic_set(&h->am72_pending, 0);
	atomic_set(&h->am72_err, 0);
	h->am72_irqs = h->am72_since_done = h->am72_storms = h->am72_done_irqs = 0;
	h->am72_seen1 = h->am72_seen2 = h->am72_statusx_after = 0;
	h->am72_statusx_checked = false;
	init_waitqueue_head(&h->am72_wq);
	ret = request_irq(h->am72_irq, am72_yuv_irq, 0, "cmf-cp12-am72-yuva", h);
	if (ret)
		return ret;
	h->am72_on = true;
	ret = cp12_write(p, YUV_OUTER, AM72_YUV_INT2_EN, AM72_INT2_MASK);
	ret = ret ?: cp12_write(p, YUV_OUTER, AM72_YUV_INT_EN, AM72_INT_MASK);
	en = cp12_read(p, YUV_OUTER, AM72_YUV_INT_EN);
	en2 = cp12_read(p, YUV_OUTER, AM72_YUV_INT2_EN);
	if (!ret && (en != AM72_INT_MASK || en2 != AM72_INT2_MASK))
		ret = -EIO;
	pr_info("cp12 am72 on irq=%d en=%08x en2=%08x result=%d\n", h->am72_irq, en, en2, ret);
	return ret; /* on error the teardown path turns it off */
}

static u32 am72_yuv_irq_take(struct cp12 *p, unsigned int word)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	return atomic_xchg(word ? &h->am72_int2 : &h->am72_int1, 0);
}

static int am72_yuv_irq_wait(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	wait_event_timeout(h->am72_wq, atomic_read(&h->am72_pending), msecs_to_jiffies(5));
	atomic_set(&h->am72_pending, 0);
	return atomic_read(&h->am72_err);
}

static int cp12_sensor_kick(struct cp12 *p)
{
	struct cp9_hw *h = container_of(p, struct cp9_hw, probe);

	/* cp12_sensor(on) took the I2C client's device lock, as the ABI requires. */
	if (!h->sensor_owned || !h->sensor_op)
		return -ENODEV;
	if (p->am73) {
		int ret = am76_cache_sensor_controls(h, true);

		if (ret)
			return ret;
	}
	return h->sensor_op(h->sensor, h, CMF_SENSOR_KICK, NULL);
}

static const struct cp12_ops cp12_hw_ops = {
	.smi_snapshot = am63_snapshot, .smi_sample = am63_route_sample,
	.claim = cp12_claim, .enable = cp12_enable, .drop = cp12_drop,
	.read = cp12_mmio_read, .write = cp12_mmio_write, .fill = cp12_fill,
	.reset_delay=cp27_reset_delay,
 .bank_snapshot=am31_bank_snapshot,
 .cq_publish=cp12_cq_publish, .cq_integrity=cp12_cq_integrity,
 .raw_irq_status=am38_raw_irq_status,.cq_irq_status=am38_cq_irq_status,
 .sof_start=am38_sof_start,.sof_stop=am38_sof_stop,.sof_result=am38_sof_result,
 .map = cp12_map, .arm = cp12_arm, .unmap = cp12_unmap, .faulted = cp12_faulted,
	.route = cp12_route, .sensor = cp12_sensor, .inspect = cp12_inspect,
	.pause = cp12_pause, .tight_pause = cp12_tight_pause, .now = cp12_now, .log_pcsr = am15_log_pcsr,
	.copy_frame = cp12_copy_frame,
	.yuv_irq = am72_yuv_irq_ctl, .yuv_irq_take = am72_yuv_irq_take,
	.yuv_irq_wait = am72_yuv_irq_wait, .sensor_kick = cp12_sensor_kick,
};

static struct cp9_hw hardware = { .probe = { .ops = &cp12_hw_ops } };

static int cp12_session(void);
static int am73_register(void);

static int __init cp12_init(void)
{
	struct cp12 *p = &hardware.probe;

	if ((imgo_payload || imgo_fmt) &&
	    (arm != 1 || variant != 23 || imgo_sel != 2 || !q2_trace ||
	     !larb_tag || !dense_trace || imgo_off || imgo_debug || imgo_wfbc ||
	     rawi || mod3_disable || !imgo_payload ||
	     (imgo_fmt && (kstrtouint(imgo_fmt, 10, &p->imgo_fmt) ||
			   p->imgo_fmt > 3)))) {
		pr_err("cp12 am54 admission refused\n");
		return -EINVAL;
	}
	p->am54 = imgo_payload;
	/* Am55 changes only the IMGO descriptor size, on the Q2P path at format 0. */
	if ((imgo_wide || imgo_narrow || imgo_full) &&
	    (!imgo_payload || p->imgo_fmt || imgo_wide + imgo_narrow + imgo_full != 1)) {
		pr_err("cp12 am54 admission refused (am55 wide geometry)\n");
		return -EINVAL;
	}
	p->imgo_wide = imgo_wide;
	p->imgo_narrow = imgo_narrow || imgo_full;
	p->imgo_full = imgo_full;
	if (yuv_credit && (yuv_credit > 3 || !imgo_full)) {
		pr_err("cp12 am54 admission refused (am58 yuv credit)\n");
		return -EINVAL;
	}
	if ((am63_route && (!imgo_full || snapshot || (yuv_credit && !am65_credit_trace))) ||
	    (am64_apb_vote && !am63_route) ||
	    (am65_credit_trace && (!am64_apb_vote || !am63_route || yuv_credit != 3)) ||
	    (am66_export && !am65_credit_trace) ||
	    (am67_post_vf && !am66_export) ||
	    (am68_stream && !am67_post_vf) ||
	    (am69_one_ahead && !am68_stream) ||
	    (am70_copy && !am69_one_ahead) ||
	    (am72_irq && !am70_copy) ||
	    (am72b_wb && !am72_irq) ||
	    (am72c_long && !am72b_wb) ||
	    (am72d_kick && !am72c_long) ||
	    (am73_v4l2 && !am72d_kick) ||
	    (am74_restart && !am73_v4l2)) {
		pr_err("cp12 route capture admission refused\n");
		return -EINVAL;
	}
	p->am65 = am65_credit_trace;
	p->am66 = am66_export;
	p->am67 = am67_post_vf;
	p->am68 = am68_stream;
	p->am69 = am69_one_ahead;
	p->am70 = am70_copy;
	p->am72 = am72_irq;
	p->am72c = am72c_long;
	p->am72d = am72d_kick;
	p->am73 = am73_v4l2;
	p->yuv_credit = yuv_credit;
	if (!arm) {
		pr_info("cp12 disarmed\n");
		return 0;
	}
	if (arm != 1 || (variant != 14 && variant != 15 && variant != 16 && variant != 17 && variant != 18 && variant != 19 && variant != 20 && variant != 21 && variant != 22 && variant != 23 && variant > 10))
		return -EINVAL;
	if (imgo_sel > 3 || (imgo_sel && variant != 23))
		return -EINVAL;
	if (q2_trace && (variant != 23 || imgo_sel != 2))
		return -EINVAL;
	if (imgo_off && (variant != 23 || imgo_sel != 2))
		return -EINVAL;
	if (larb_tag && (!q2_trace || imgo_off))
		return -EINVAL;
	if (imgo_wfbc && !larb_tag)
		return -EINVAL;
	if (imgo_debug && (!larb_tag || imgo_wfbc))
		return -EINVAL;
	/* Am48 rides the reviewed Q2D path and must never combine with the
	 * WFBC or IMGO-off variants; it may only clear defined MOD3 bits. */
	if (mod3_disable && (variant != 23 || imgo_sel != 2 || !q2_trace ||
	                    !larb_tag || imgo_off || imgo_wfbc))
		return -EINVAL;
	if (mod3_disable & ~AM48_MOD3_MASK)
		return -EINVAL;
	/* Am49 rides the same reviewed Q2D path and must not fight the WFBC
	 * or IMGO-off variants. */
	if (rawi && (variant != 23 || imgo_sel != 2 || !q2_trace || !larb_tag ||
	             imgo_off || imgo_wfbc))
		return -EINVAL;
	/* Am52 only adds reads (and one restored debug-mux word) to the
	 * reviewed Q2L and R paths; it never combines with the writing variants. */
	if (dense_trace && (variant != 23 || imgo_sel != 2 || !q2_trace || imgo_debug ||
	                    imgo_wfbc || rawi || mod3_disable || (!larb_tag && !imgo_off)))
		return -EINVAL;
	p->am52 = dense_trace;
	p->am52_blocked_us = -1;
	p->imgo_debug = imgo_debug;
	p->mod3_disable = mod3_disable;
	p->rawi = rawi;
	p->imgo_wfbc = imgo_wfbc;
	p->larb_capture = larb_tag;
	p->q2_trace = q2_trace;
	p->imgo_sel = imgo_sel;
	result = cp12_boot_approved();
	if (result) {
		pr_err("cp12 boot hash gate result=%d\n", result);
		return result;
	}
	if (broker_fd < 0 || !am74_restart || yuv_credit != 3)
		return -EACCES;
	result = mt6878_camera_yuv_bind(broker_fd, &broker_generation);
	if (result)
		return result;
	result = cp12_load_private(dm_file, hardware.private_dm, CP12_DM_WORDS,
				   variant == AM16_D ? am16_dm_hash : NULL);
	if (!result && (variant == AM16_D || variant == 7 || variant >= 9)) {
		result = cp12_load_private(replay_file, hardware.private_replay,
					   ARRAY_SIZE(am16_destinations), am16_replay_hash);
		if (!result) {
   if (variant == AM16_D) p->replay = hardware.private_replay;
   else if(variant >= 9) { p->cq_words=hardware.private_replay; }
   else {
    unsigned int i;
    for (i = 0; i < ARRAY_SIZE(am16_destinations); i++)
     if (am16_destinations[i].bank == RAW_OUTER && am16_destinations[i].offset == 0x94)
      p->vendor_done = hardware.private_replay[i];
   }
  }
	}
	if (result) {
		memzero_explicit(hardware.private_dm, sizeof(hardware.private_dm));
		pr_err("cp12 private file gate result=%d\n", result);
		return result;
	}
	if(!result && (variant==10 || variant>=14))
  result=cp12_load_private(init_file,hardware.private_init,ARRAY_SIZE(am27_init),am27_init_hash);
 if(result) { memzero_explicit(hardware.private_dm,sizeof(hardware.private_dm));
  memzero_explicit(hardware.private_replay,sizeof(hardware.private_replay));return result; }
 if(!result && variant>=14) result=cp12_load_private(image_file_path,hardware.private_image,ARRAY_SIZE(am31_dest),variant>=16 ? am33_s_hash : variant==15 ? am32_o1_hash : am31_hash);
 if(!result && variant>=16) result=cp12_load_private(stats_file,hardware.private_stats,ARRAY_SIZE(hardware.private_stats),am33_stats_hash);
 if(!result && variant>=16) result=am33_validate(hardware.private_stats);
 if(!result && variant==22) result=cp12_load_private(z_file,hardware.private_z,AM40_Z_WORDS,am40_z_hash);
 if(result) return result;
 if(snapshot && variant!=10 && variant<14) return -EINVAL;
 if(snapshot) {hardware.snapshot=vzalloc(AM31_SNAPSHOT_BYTES);if(!hardware.snapshot) return -ENOMEM;}
 if(variant==23) pr_info("cp12 variant=Q imgo_rows=%u\n",AM41_IMGO_ROWS);else if(variant==22) pr_info("cp12 variant=Z words=%u\n",(unsigned int)AM40_Z_WORDS);else if(variant==20) pr_info("cp12 variant=X per_frame_cq=1\n");else if(variant==21) pr_info("cp12 variant=Y priority=1\n");else if(variant==19) pr_info("cp12 variant=W table_words=%u\n",AM36_TABLE_WORDS);else if(variant==18) pr_info("cp12 variant=V lsci_slot=%u\n",AM35_LSCI_SLOT);else if(variant==17) pr_info("cp12 variant=%s raw_mux=%d raw_source=0x%x\n", CMF_RAW_MUX_INDEX==7 ? "U" : "T", CMF_RAW_MUX_INDEX, RAW_SOURCE);else if(variant==16) pr_info("cp12 variant=S\n");else if(variant==15) pr_info("cp12 variant=O1\n");else if(variant==14) pr_info("cp12 variant=N\n");else pr_info("cp12 variant=%c\n", 'A'+variant);
	p->dm = hardware.private_dm;
	p->stock_geometry = variant == AM18_E;
 p->stock_input = variant >= 17;
 p->lsci = variant >= 18 && variant != 23;
 p->imgo = variant == 23 && !imgo_off;
 p->ltm = variant == 19 || variant == 20 || variant == 21 || variant == 22;
 p->am40z = variant == 22; p->z_words = hardware.private_z;
 p->per_frame_cq = variant == 20;
 p->priority_variant = variant == 21;
 if(p->ltm) {
  /* The CQ table is the hash-gated image's own RAW 0x6000-0x7cac run. */
  if(am31_dest[AM36_IMAGE_TABLE_FIRST].bank!=RAW_OUTER || am31_dest[AM36_IMAGE_TABLE_FIRST].off!=0x6000 ||
     am31_dest[AM36_IMAGE_TABLE_FIRST+AM36_TABLE_WORDS-1].bank!=RAW_OUTER ||
     am31_dest[AM36_IMAGE_TABLE_FIRST+AM36_TABLE_WORDS-1].off!=0x7cac) return -EINVAL;
  p->cq_table=hardware.private_image+AM36_IMAGE_TABLE_FIRST;
 }
	p->fbc_probe = variant == AM15_A || variant >= 5;
	p->tg_probe = variant == AM15_A || variant >= 5;
 p->am21 = variant == AM15_A || variant >= 6;
 p->dcm_off = variant == 6;
 p->vendor_init = variant == 7;
	p->tg_bus8 = variant >= 8;
 p->cq_path = variant >= 9;
 p->stock_reset = variant == 10 || variant >= 14;
 p->full_image=variant>=14;p->stats=variant>=16;p->stats_words=hardware.private_stats;p->image_words=hardware.private_image;
 p->snapshot_requested=snapshot;
 p->init_words=hardware.private_init;
 if(p->cq_path) {
  if(variant>=16) {
   hardware.stats_map=symbol_get(mt6878_disp_iommu_rawa_stats_map);
   if(!hardware.stats_map) {
    memzero_explicit(hardware.private_replay,sizeof(hardware.private_replay));
    memzero_explicit(hardware.private_dm,sizeof(hardware.private_dm));
    pr_err("cp12 Am33 requires the 104e statistics owner ABI; refusing before acquisition\n");
    return -EOPNOTSUPP;
   }
  }
  hardware.cq_map=symbol_get(mt6878_disp_iommu_rawa_cq_map);
  if(!hardware.cq_map) {
   memzero_explicit(hardware.private_replay,sizeof(hardware.private_replay));
   memzero_explicit(hardware.private_dm,sizeof(hardware.private_dm));
   pr_err("cp12 Am23 requires offline CQ owner ABI; refusing before acquisition\n");
   return -EOPNOTSUPP;
  }
  p->cq_blob=&hardware.cq_blob;
 }
 p->late_toggle = variant == 5;
 if (p->am54) {
  hardware.imgo_payload = kvmalloc(cp12_payload_bytes(p), GFP_KERNEL);
  if (!hardware.imgo_payload) {
   symbol_put(mt6878_disp_iommu_rawa_stats_map);
   symbol_put(mt6878_disp_iommu_rawa_cq_map);
   vfree(hardware.snapshot);
   hardware.snapshot = NULL;
   return -ENOMEM;
  }
 }
 if (p->am70) {
  unsigned int i;
  bool ok = true;

  for (i = 0; i < ARRAY_SIZE(hardware.am70_frames); i++) {
   hardware.am70_frames[i] = kvmalloc(CP12_NV21_BYTES, GFP_KERNEL);
   ok = ok && hardware.am70_frames[i];
  }
  hardware.am72b_inval_ns = hardware.am72b_inval_max_ns = 0;
  hardware.am72b_copies = hardware.am72b_samples = hardware.am72b_mismatch = 0;
  if (ok && am72b_wb) {
   hardware.am72b_slot = memremap(POOL_BASE + POOL_OFFSET, CP12_NV21_BYTES, MEMREMAP_WB);
   pr_info("cp12 am72b wb map=%d\n", hardware.am72b_slot ? 0 : -ENOMEM);
   ok = !!hardware.am72b_slot;
  }
  if (!ok) {
   for (i = 0; i < ARRAY_SIZE(hardware.am70_frames); i++) {
    kvfree(hardware.am70_frames[i]);
    hardware.am70_frames[i] = NULL;
   }
   if (hardware.am72b_slot)
    memunmap(hardware.am72b_slot);
   hardware.am72b_slot = NULL;
   kvfree_sensitive(hardware.imgo_payload, cp12_payload_bytes(p));
   hardware.imgo_payload = NULL;
   symbol_put(mt6878_disp_iommu_rawa_stats_map);
   symbol_put(mt6878_disp_iommu_rawa_cq_map);
   vfree(hardware.snapshot);
   hardware.snapshot = NULL;
   return -ENOMEM;
  }
 }
	if (am73_v4l2)
		return am73_register();
	return cp12_session();
}

/* The guarded run and its after-release work; from init, or from the Am73 thread. */
static int cp12_session(void)
{
	struct cp12 *p = &hardware.probe;

	result = cp12_run(p);
 if (broker_fd < 0 && p->am54 && hardware.imgo_payload_ready && !p->pinned &&
     (!am74_restart || am73.streams <= 1) &&
     !hardware.release_uncertain && !cp12_faulted(p)) {
  char payload_path[64];
  int save;

  if (p->yuv_credit)
   snprintf(payload_path, sizeof(payload_path), "%s/Q2Y%s.bin", am58_dir(p->yuv_credit), am58_tag(p->yuv_credit));
  else if (p->imgo_full)
   snprintf(payload_path, sizeof(payload_path), "/root/cmf-cp12-am64/Q2F.bin");
  else if (p->imgo_narrow)
   snprintf(payload_path, sizeof(payload_path), "/root/cmf-cp12-am56/Q2N.bin");
  else if (p->imgo_wide)
   snprintf(payload_path, sizeof(payload_path), "/root/cmf-cp12-am55/Q2W.bin");
  else
   snprintf(payload_path, sizeof(payload_path), AM54_STAGE "/Q2P-f%u.bin", p->imgo_fmt);
  save = cp12_save_private(payload_path, hardware.imgo_payload, cp12_payload_bytes(p));
  pr_info("cp12 am54 payload format=%u bytes=%u after_release=1 result=%d\n",
          p->imgo_fmt, cp12_payload_bytes(p), save);
  result = save ?: result;
 }
 if (!am74_restart) {
  kvfree_sensitive(hardware.imgo_payload, cp12_payload_bytes(p));
  hardware.imgo_payload = NULL;
 }
 if (p->am70) {
  const unsigned int keep[3] = { 1, am68_target(p) / 2, am68_target(p) };
  unsigned int i;

  for (i = 0; i < 3; i++) {
   char path[64];
   int save = -ENODATA;

   if (!p->am73 && p->am68_done >= keep[i] && !p->pinned && !hardware.release_uncertain &&
       !cp12_faulted(p)) {
    snprintf(path, sizeof(path), "%s/Q2Y%s-f%02u.nv21", am58_dir(p->yuv_credit),
             am58_tag(p->yuv_credit), keep[i]);
    save = cp12_save_private(path, hardware.am70_frames[i], CP12_NV21_BYTES);
   }
   pr_info("cp12 am70 save frame=%u result=%d\n", keep[i], save);
  }
  for (i = 0; !am74_restart && i < ARRAY_SIZE(hardware.am70_frames); i++) {
   kvfree(hardware.am70_frames[i]);
   hardware.am70_frames[i] = NULL;
  }
  if (hardware.am72b_slot) {
   pr_info("cp12 am72b wb copies=%u inval_us_max=%llu inval_us_avg=%llu samples=%u mismatches=%u\n",
           hardware.am72b_copies, div_u64(hardware.am72b_inval_max_ns, 1000),
           hardware.am72b_copies ? div_u64(hardware.am72b_inval_ns, 1000ULL * hardware.am72b_copies) : 0,
           hardware.am72b_samples, hardware.am72b_mismatch);
   if (!am74_restart) {
    memunmap(hardware.am72b_slot);
    hardware.am72b_slot = NULL;
   }
  }
 }
 if(broker_fd < 0 && snapshot && hardware.snapshot_done && !p->pinned && !hardware.release_uncertain) {
  int snapret=am31_snapshot_save(&hardware);result=snapret ?: result;
 }
 if (!am74_restart) {
  vfree(hardware.snapshot);
  hardware.snapshot = NULL;
 }
 memzero_explicit(hardware.private_image,sizeof(hardware.private_image));
 memzero_explicit(hardware.private_init,sizeof(hardware.private_init));
 if(p->cq_path) pr_info("cp12 am24 CQ status=%08x done=%u inflight=%u result=%d\n",
                        p->cq_status,p->cq_done,p->cq_inflight,result);
	memzero_explicit(hardware.private_replay, sizeof(hardware.private_replay));
	memzero_explicit(hardware.private_dm, sizeof(hardware.private_dm));
	if (broker_fd < 0 && (!am74_restart || am73.streams == 1) && p->yuv_credit && hardware.image && p->vf_attempted && (p->y_rows || p->uv_rows) &&
	    !p->pinned && !hardware.release_uncertain && !cp12_faulted(p)) {
		char nv21_path[64];
		int save;

		snprintf(nv21_path, sizeof(nv21_path), "%s/Q2Y%s-nv21.bin", am58_dir(p->yuv_credit), am58_tag(p->yuv_credit));
		save = cp12_save_private(nv21_path, hardware.image, CP12_NV21_BYTES);
		pr_info("cp12 am58 nv21 y_rows=%u uv_rows=%u bytes=%u result=%d\n",
			p->y_rows, p->uv_rows, (unsigned int)CP12_NV21_BYTES, save);
	}
	if (broker_fd < 0 && !result && !image_file && p->vf_attempted && p->y_rows && p->uv_rows) {
		image_blob.data = hardware.image;
		image_blob.size = CP12_NV21_BYTES;
		image_file = debugfs_create_blob("cmf-yuva-probe.nv21", 0400, NULL, &image_blob);
		if (IS_ERR_OR_NULL(image_file)) {
			result = image_file ? PTR_ERR(image_file) : -ENODEV;
			image_file = NULL;
		}
	}
	if (hardware.image && hardware.image != image_blob.data) {
		kvfree(hardware.image);
		hardware.image = NULL;
	}
	pinned = p->pinned || hardware.release_uncertain;
	if (p->pinned)
		__module_get(THIS_MODULE);
	pr_info("cp12 phase=%s result=%d lease_pinned=%u release_uncertain=%u faults=%d frames=%u y_rows=%u uv_rows=%u exported=%u\n",
		p->phase, result, p->pinned, hardware.release_uncertain, atomic_read(&hardware.fault),
		p->frames, p->y_rows, p->uv_rows, !!image_file);
	return pinned ? 0 : result;
}

/* Am74: the just-prepared state (private data loaded, buffers allocated,
 * symbol references taken), restored before each further stream. */
static struct cp9_hw am74_saved;

static void am73_summary(void)
{
	if (am73.summarized)
		return;
	am73.summarized = true;
	pr_info("cp12 am73 summary stream=%u delivered=%u ring_drops=%u seq_gaps=%u read_faults=%u last_seq=%u session=%d\n",
		am73.streams, am73.delivered, am73.ring_drops, am73.seq_gaps, am73.read_faults,
		am73.last_seq, am73.session_ret);
}

static int am73_thread(void *unused)
{
	am73.session_ret = cp12_session();
	WRITE_ONCE(am73.ended, true);
	if (!READ_ONCE(hardware.probe.am73_stop) || am73.session_ret)
		vb2_queue_error(&am73.queue);
	complete_all(&am73.done);
	return 0;
}

/* Allocations and references held for the load (freed at exit). */
static void am73_unused_cleanup(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(hardware.am70_frames); i++) {
		kvfree(hardware.am70_frames[i]);
		hardware.am70_frames[i] = NULL;
	}
	if (hardware.am72b_slot)
		memunmap(hardware.am72b_slot);
	hardware.am72b_slot = NULL;
	kvfree_sensitive(hardware.imgo_payload, cp12_payload_bytes(&hardware.probe));
	hardware.imgo_payload = NULL;
	if (hardware.stats_map)
		symbol_put(mt6878_disp_iommu_rawa_stats_map);
	if (hardware.cq_map)
		symbol_put(mt6878_disp_iommu_rawa_cq_map);
	hardware.stats_map = NULL;
	hardware.cq_map = NULL;
	vfree(hardware.snapshot);
	hardware.snapshot = NULL;
	memzero_explicit(hardware.private_image, sizeof(hardware.private_image));
	memzero_explicit(hardware.private_init, sizeof(hardware.private_init));
	memzero_explicit(hardware.private_replay, sizeof(hardware.private_replay));
	memzero_explicit(hardware.private_dm, sizeof(hardware.private_dm));
}

/* Am74: back to the just-prepared state after a clean stream. drop() put the
 * IOMMU owner symbols, so take them again. The buffers are the same ones. */
static int am74_rearm(void)
{
	memcpy(&hardware, &am74_saved, sizeof(hardware));
	if (hardware.cq_map) {
		hardware.cq_map = symbol_get(mt6878_disp_iommu_rawa_cq_map);
		if (!hardware.cq_map) {
			hardware.stats_map = NULL;
			return -EOPNOTSUPP;
		}
	}
	if (hardware.stats_map) {
		hardware.stats_map = symbol_get(mt6878_disp_iommu_rawa_stats_map);
		if (!hardware.stats_map) {
			if (hardware.cq_map)
				symbol_put(mt6878_disp_iommu_rawa_cq_map);
			hardware.cq_map = NULL;
			return -EOPNOTSUPP;
		}
	}
	result = -EINPROGRESS;
	pr_info("cp12 am74 rearm stream=%u\n", am73.streams + 1);
	return 0;
}

/* Called with am73.lock held. */
static void am73_stop_locked(void)
{
	if (!am73.started)
		return;
	if (!READ_ONCE(am73.ended)) {
		WRITE_ONCE(hardware.probe.am73_stop, true);
		am73.stopped_by_close = true;
	}
	wait_for_completion(&am73.done);
	am73_summary();
}

/* With am73.lock held: 0 a stream is running, 1 no stream (EOF), <0 error.
 * A new stream follows only a clean one that a close stopped. */
static int am73_start_locked(void)
{
	int ret;

	if (am73.started && !READ_ONCE(am73.ended))
		return 0;
	if (am73.started) {
		if (!am74_restart || !am73.stopped_by_close || am73.session_ret || pinned ||
		    hardware.release_uncertain || hardware.probe.pinned)
			return 1;
		ret = am74_rearm();
		if (ret)
			return ret;
	}
	am73.delivered = am73.ring_drops = am73.seq_gaps = am73.read_faults = am73.last_seq = 0;
	am73.session_ret = 0;
	am73.summarized = false;
	am73.stopped_by_close = false;
	WRITE_ONCE(am73.ended, false);
	reinit_completion(&am73.done);
	am73.started = true;
	am73.streams++;
	am73.thread = kthread_run(am73_thread, NULL, "cmf-yuv-am73");
	if (IS_ERR(am73.thread)) {
		ret = PTR_ERR(am73.thread);
		am73.session_ret = ret;
		WRITE_ONCE(am73.ended, true);
		complete_all(&am73.done);
		return ret;
	}
	return 0;
}

struct cmf_slot {
	void *data;
	refcount_t users;
};

static void cmf_slot_put(void *data)
{
	struct cmf_slot *slot = data;

	if (refcount_dec_and_test(&slot->users)) {
		vfree(slot->data);
		kfree(slot);
	}
}

static void *cmf_slot_alloc(struct vb2_buffer *vb, struct device *dev,
			    unsigned long size)
{
	struct cmf_slot *slot;

	if (size != PAGE_ALIGN(AM73_IMAGE_BYTES))
		return ERR_PTR(-EINVAL);
	slot = kzalloc(sizeof(*slot), GFP_KERNEL);
	if (!slot)
		return ERR_PTR(-ENOMEM);
	slot->data = vmalloc_user(size);
	if (!slot->data) {
		kfree(slot);
		return ERR_PTR(-ENOMEM);
	}
	refcount_set(&slot->users, 1);
	return slot;
}

static void *cmf_slot_vaddr(struct vb2_buffer *vb, void *data)
{
	return ((struct cmf_slot *)data)->data;
}

static unsigned int cmf_slot_users(void *data)
{
	return refcount_read(&((struct cmf_slot *)data)->users);
}

static void cmf_vma_open(struct vm_area_struct *vma)
{
	struct cmf_slot *slot = vma->vm_private_data;

	refcount_inc(&slot->users);
}

static void cmf_vma_close(struct vm_area_struct *vma)
{
	cmf_slot_put(vma->vm_private_data);
}

static const struct vm_operations_struct cmf_vm_ops = {
	.open = cmf_vma_open,
	.close = cmf_vma_close,
};

static int cmf_slot_mmap(void *data, struct vm_area_struct *vma)
{
	struct cmf_slot *slot = data;
	int ret;

	if (vma->vm_pgoff || vma->vm_end - vma->vm_start > PAGE_ALIGN(AM73_IMAGE_BYTES) ||
	    vma->vm_flags & VM_EXEC)
		return -EINVAL;
	ret = remap_vmalloc_range(vma, slot->data, 0);
	if (ret)
		return ret;
	vm_flags_clear(vma, VM_MAYEXEC);
	vm_flags_set(vma, VM_DONTEXPAND | VM_DONTDUMP);
	vma->vm_ops = &cmf_vm_ops;
	vma->vm_private_data = slot;
	cmf_vma_open(vma);
	return 0;
}

static const struct vb2_mem_ops cmf_mem_ops = {
	.alloc = cmf_slot_alloc,
	.put = cmf_slot_put,
	.num_users = cmf_slot_users,
	.vaddr = cmf_slot_vaddr,
	.mmap = cmf_slot_mmap,
};

static int am75_setup(struct vb2_queue *q, unsigned int *count,
		      unsigned int *planes, unsigned int sizes[], struct device *devs[])
{
	if (*planes)
		return *planes == 1 && sizes[0] == AM73_IMAGE_BYTES ? 0 : -EINVAL;
	*planes = 1;
	sizes[0] = AM73_IMAGE_BYTES;
	return 0;
}

static void am75_enqueue(struct vb2_buffer *vb)
{
	struct am75_buffer *buf = container_of(to_vb2_v4l2_buffer(vb), struct am75_buffer, vb);

	spin_lock(&am73.ring_lock);
	list_add_tail(&buf->entry, &am73.pending);
	spin_unlock(&am73.ring_lock);
}

static void am75_drain(enum vb2_buffer_state state)
{
	struct am75_buffer *buf;

	while ((buf = am75_take()))
		vb2_buffer_done(&buf->vb.vb2_buf, state);
}

static int am75_start(struct vb2_queue *q, unsigned int count)
{
	int ret = am73_start_locked();

	if (ret)
		am75_drain(VB2_BUF_STATE_QUEUED);
	return ret > 0 ? -EIO : ret;
}

static void am75_stop(struct vb2_queue *q)
{
	am73_stop_locked();
	am75_drain(VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops am75_ops = {
	.queue_setup = am75_setup,
	.buf_queue = am75_enqueue,
	.start_streaming = am75_start,
	.stop_streaming = am75_stop,
};

static void am73_pix(struct v4l2_pix_format *pix)
{
	memset(pix, 0, sizeof(*pix));
	pix->width = CP12_NV21_WIDTH;
	pix->height = CP12_NV21_HEIGHT;
	pix->pixelformat = V4L2_PIX_FMT_NV21;
	pix->field = V4L2_FIELD_NONE;
	pix->bytesperline = CP12_NV21_STRIDE;
	pix->sizeimage = AM73_IMAGE_BYTES;
	pix->colorspace = V4L2_COLORSPACE_SRGB;
}

static int am73_querycap(struct file *file, void *fh, struct v4l2_capability *cap)
{
	strscpy(cap->driver, "cmf-yuv", sizeof(cap->driver));
	strscpy(cap->card, "CMF MT6878 RAW A YUV", sizeof(cap->card));
	strscpy(cap->bus_info, "platform:cmf-yuv", sizeof(cap->bus_info));
	return 0;
}

static int am73_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	if (f->index)
		return -EINVAL;
	f->pixelformat = V4L2_PIX_FMT_NV21;
	return 0;
}

static int am73_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	am73_pix(&f->fmt.pix);
	return 0;
}

static int am75_set_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	if (vb2_is_busy(&am73.queue))
		return -EBUSY;
	return am73_fmt(file, fh, f);
}

static int am73_enum_input(struct file *file, void *fh, struct v4l2_input *in)
{
	if (in->index)
		return -EINVAL;
	strscpy(in->name, "front gc16b3c", sizeof(in->name));
	in->type = V4L2_INPUT_TYPE_CAMERA;
	return 0;
}

static int am73_g_input(struct file *file, void *fh, unsigned int *i)
{
	*i = 0;
	return 0;
}

static int am73_s_input(struct file *file, void *fh, unsigned int i)
{
	return i ? -EINVAL : 0;
}

static int am73_framesizes(struct file *file, void *fh, struct v4l2_frmsizeenum *fs)
{
	if (fs->index || fs->pixel_format != V4L2_PIX_FMT_NV21)
		return -EINVAL;
	fs->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	fs->discrete.width = CP12_NV21_WIDTH;
	fs->discrete.height = CP12_NV21_HEIGHT;
	return 0;
}

static int am73_frameintervals(struct file *file, void *fh, struct v4l2_frmivalenum *fi)
{
	if (fi->index || fi->pixel_format != V4L2_PIX_FMT_NV21 ||
	    fi->width != CP12_NV21_WIDTH || fi->height != CP12_NV21_HEIGHT)
		return -EINVAL;
	fi->type = V4L2_FRMIVAL_TYPE_DISCRETE;
	fi->discrete.numerator = 1;
	fi->discrete.denominator = 30;
	return 0;
}

static int am73_parm(struct file *file, void *fh, struct v4l2_streamparm *a)
{
	if (a->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	memset(&a->parm, 0, sizeof(a->parm));
	a->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	a->parm.capture.timeperframe.numerator = 1;
	a->parm.capture.timeperframe.denominator = 30;
	a->parm.capture.readbuffers = AM73_RING;
	return 0;
}

static const struct v4l2_ioctl_ops am73_ioctl_ops = {
	.vidioc_subscribe_event = v4l2_ctrl_subscribe_event,
	.vidioc_unsubscribe_event = v4l2_event_unsubscribe,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
	.vidioc_querycap = am73_querycap,
	.vidioc_enum_fmt_vid_cap = am73_enum_fmt,
	.vidioc_g_fmt_vid_cap = am73_fmt,
	.vidioc_s_fmt_vid_cap = am75_set_fmt,
	.vidioc_try_fmt_vid_cap = am73_fmt,
	.vidioc_enum_input = am73_enum_input,
	.vidioc_g_input = am73_g_input,
	.vidioc_s_input = am73_s_input,
	.vidioc_enum_framesizes = am73_framesizes,
	.vidioc_enum_frameintervals = am73_frameintervals,
	.vidioc_g_parm = am73_parm,
	.vidioc_s_parm = am73_parm,
};

static const struct v4l2_file_operations am73_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.read = vb2_fop_read,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

static int am73_register(void)
{
	int ret;

	mutex_init(&am73.lock);
	spin_lock_init(&am73.ring_lock);
	INIT_LIST_HEAD(&am73.pending);
	init_completion(&am73.done);
	am73.queue = (struct vb2_queue) {
		.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
		.io_modes = VB2_MMAP | VB2_READ,
		.lock = &am73.lock,
		.ops = &am75_ops,
		.mem_ops = &cmf_mem_ops,
		.buf_struct_size = sizeof(struct am75_buffer),
		.timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC,
		.min_queued_buffers = 1,
		.min_reqbufs_allocation = AM73_RING,
	};
	/* gc16b3c preview mode: exposure in even lines, gain in Q10. */
	v4l2_ctrl_handler_init(&am76_controls, AE_COUNT);
	ae_ctrls[AE_MODE] = v4l2_ctrl_new_std_menu(&am76_controls, &am77_ctrl_ops,
			V4L2_CID_EXPOSURE_AUTO, V4L2_EXPOSURE_MANUAL, 0, V4L2_EXPOSURE_MANUAL);
	ae_ctrls[AE_LINES] = v4l2_ctrl_new_std(&am76_controls, NULL, V4L2_CID_EXPOSURE,
					  4, 3664 - 16, 2, 0x648);
	ae_ctrls[AE_GAIN] = v4l2_ctrl_new_std(&am76_controls, NULL, V4L2_CID_ANALOGUE_GAIN,
				      1024, 16 * 1024, 1, 1024);
	ret = am76_controls.error;
	if (!ret)
		v4l2_ctrl_auto_cluster(AE_COUNT, ae_ctrls, V4L2_EXPOSURE_MANUAL, true);
	if (!ret)
		ret = vb2_queue_init(&am73.queue);
	if (!ret) {
		strscpy(am73.v4l2.name, "cmf-yuv", sizeof(am73.v4l2.name));
		ret = v4l2_device_register(NULL, &am73.v4l2);
	}
	if (!ret) {
		strscpy(am73.vdev.name, "cmf-yuv", sizeof(am73.vdev.name));
		am73.vdev.v4l2_dev = &am73.v4l2;
		am73.vdev.ctrl_handler = &am76_controls;
		am73.vdev.queue = &am73.queue;
		am73.vdev.lock = &am73.lock;
		am73.vdev.fops = &am73_fops;
		am73.vdev.ioctl_ops = &am73_ioctl_ops;
		am73.vdev.release = video_device_release_empty;
		am73.vdev.vfl_dir = VFL_DIR_RX;
		am73.vdev.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_READWRITE | V4L2_CAP_STREAMING;
		if (am74_restart)
			memcpy(&am74_saved, &hardware, sizeof(hardware));
		result = -EINPROGRESS;
		ret = video_register_device(&am73.vdev, VFL_TYPE_VIDEO, -1);
		if (ret)
			v4l2_device_unregister(&am73.v4l2);
	}
	if (ret) {
		v4l2_ctrl_handler_free(&am76_controls);
		am73_unused_cleanup();
		pr_err("cp12 am73 register result=%d\n", ret);
		return ret;
	}
	am73.registered = true;
	pr_info("cp12 am73 registered node=%s ring=%u image_bytes=%u\n",
		video_device_node_name(&am73.vdev), AM73_RING, (unsigned int)AM73_IMAGE_BYTES);
	return 0;
}

static void __exit cp12_exit(void)
{
	if (am73.registered) {
		mutex_lock(&am73.lock);
		if (am73.started)
			am73_stop_locked();
		if (!am73.started || am74_restart)
			am73_unused_cleanup();
		mutex_unlock(&am73.lock);
		memzero_explicit(&am74_saved, sizeof(am74_saved));
		video_unregister_device(&am73.vdev);
		v4l2_ctrl_handler_free(&am76_controls);
		v4l2_device_unregister(&am73.v4l2);
	}
	debugfs_remove(image_file);
	if (image_blob.data != hardware.image)
		kvfree(image_blob.data);
	kvfree(hardware.image);
}

module_init(cp12_init);
module_exit(cp12_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Stage 104g broker-owned RAW A to YUV A NV21 capture");
