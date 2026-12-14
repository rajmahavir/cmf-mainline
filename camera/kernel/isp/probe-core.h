/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_RAWA_PROBE_CORE_H
#define CMF_RAWA_PROBE_CORE_H

#include <linux/bits.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/printk.h>
#include <linux/sched.h>
#include <linux/sizes.h>
#include <linux/string.h>
#include <linux/types.h>

#define RAW_OUT 0x1a030000U
#define RAW_IN 0x1a038000U
#define LARB16_BASE 0x1a026000U /* 104b owner: RAWA_LARB_BASE */
#define PORT_CON (LARB16_BASE + 0x394)
#define PORT_OSTD (LARB16_BASE + 0x294)
#define PORT_INT_OSTD (LARB16_BASE + 0x794)
#define PORT_MASK (GENMASK(15, 8) | BIT(0))
#define SLOT_IOVA 0x30010000U
#define SLOT_BYTES 0x390000U
#define IMGO_ROW_BYTES 0x0b40U
#define IMGO_ROWS 0x0510U
#define IMGO_IMAGE_BYTES (IMGO_ROW_BYTES * IMGO_ROWS)
#define POOL_BASE 0x60000000U
#define POOL_BYTES SZ_8M
#define POOL_OFFSET SZ_64K
#define FILL 0xa5

#define MOD_EN 0x0000
#define SEP_ENABLE BIT(1)
#define MOD5_EN 0x0010
#define IMGO_ENABLE BIT(0)
#define MISC 0x0060
#define SEL2 0x0068
#define IMGO_SEL_MASK GENMASK(11, 10)
#define FMT_SEL 0x0070
#define FMT2_SEL 0x0074
#define SW_CTL 0x00c4
#define INT_EN 0x0100
#define MOD5_REQ_STATUS 0x0350
#define MOD5_RDY_STATUS 0x0370
#define CQ_EN 0x0400
#define CQ_THR0_CTL 0x0410
#define CQ_SUB_EN 0x0430
#define CQ_SUB_THR0_CTL 0x0440
#define SEN_MODE 0x0700
#define VF_CON 0x0704
#define GRAB_X 0x0708
#define GRAB_Y 0x070c
#define PATH 0x0710
#define SOF_COUNT 0x0720
#define FRAME_SIZE 0x0738
#define TG_STATE 0x073c
#define DMA_ERR_CTRL 0x4060
#define DMA_IDLE 0x4068
#define DMA_DBG_SEL 0x4070
#define DMA_DBG_PORT 0x4074
#define DMA_DBG_MUX GENMASK(23, 0)
#define DMA_DBG_CRC_EN BIT(24)
#define IMGO_LOW_LATENCY 0x4090
#define IMGO_BASE 0x4760
#define IMGO_CON0 0x4780
#define IMGO_CON4 0x4790
#define IMGO_ERR_STAT 0x4794
/* ISP7SP dump_raw_dma_err_st() includes IMGO_R1 and tests the low halfword. */
#define IMGO_ERR_MASK GENMASK(15, 0)
#define IMGO_FBC_CTL1 0x3d00
#define IMGO_WFBC_EN 0x03b0
#define IMGO_FBC_MODE (BIT(15) | BIT(14))
#define DB_EN BIT(4)
#define DB_FORCE BIT(5)
#define TG_DB_DIS BIT(8)
#define TG_ENABLE BIT(0)
#define TG_IDLE_MASK GENMASK(13, 8)
#define TG_IDLE BIT(8)
#define TG_STOP_MS 100
#define PIXEL_GRAB_X 0x01200000U
#define PIXEL_GRAB_Y 0x05100000U
#define PIXEL_FRAME_SIZE 0x01200510U
#define IMGO_FRAME_MS 500

struct cp9;
struct cp9_frame_sample {
	u32 sof, size, state, vf;
};

struct cp9_ops {
	u32 imgo_flow_errors;
	int (*claim)(struct cp9 *p);
	int (*power_raw)(struct cp9 *p);
	int (*clock_raw)(struct cp9 *p);
	int (*clock_larb)(struct cp9 *p);
	int (*hold_receiver)(struct cp9 *p);
	int (*drop)(struct cp9 *p);
	u32 (*read)(struct cp9 *p, u32 address);
	int (*write)(struct cp9 *p, u32 address, u32 value);
	int (*fill)(struct cp9 *p);
	int (*map)(struct cp9 *p);
	int (*arm)(struct cp9 *p, int (*callback)(void *));
	int (*route)(struct cp9 *p, bool on);
	int (*sensor)(struct cp9 *p, bool on);
	void (*report_seninf)(struct cp9 *p);
	void (*report_hops)(struct cp9 *p, s64 ms, bool final,
			    const struct cp9_frame_sample *sample);
	int (*verify_guards)(struct cp9 *p);
	int (*save_error_image)(struct cp9 *p);
	int (*unmap)(struct cp9 *p);
	int (*faulted)(struct cp9 *p);
	void (*pause)(struct cp9 *p);
	ktime_t (*now)(struct cp9 *p);
};

struct cp9 {
	const struct cp9_ops *ops;
	const char *step;
	const char *cold_first;
	const char *pixel_first;
	const char *teardown_first;
	u32 pixel_address;
	bool pixel_setup;
	bool imgo_trial;
	bool imgo_started;
	bool imgo_stopping;
	bool imgo_frame;
	bool imgo_ostd_busy;
	bool imgo_diagnostics;
	bool err_release;
	bool pinned;
	bool translated;
	dma_addr_t iova;
	u32 frame_size, tg_state, frames, gate_word;
	u32 imgo_errors;
	unsigned int imgo_changed_rows;
	u32 latch_before, latch_early, latch_after;
};

struct cp9_reg {
	u16 off;
	u32 mask;
	u32 pattern;
};

static const struct {
	const char *name;
	u16 off;
} imgo_cold_regs[] = {
	{ "CON0", IMGO_CON0 }, { "CON1", 0x4784 }, { "CON2", 0x4788 },
	{ "CON3", 0x478c }, { "CON4", IMGO_CON4 }, { "LOW_LATENCY", IMGO_LOW_LATENCY },
	{ "BASE", IMGO_BASE }, { "BASE_MSB", 0x4764 },
	{ "OFFSET", 0x4768 }, { "OFFSET_MSB", 0x476c },
	{ "XSIZE", 0x4770 }, { "YSIZE", 0x4774 }, { "STRIDE", 0x4778 },
	{ "SEL", 0x0064 }, { "SEL2", SEL2 }, { "FMT_SEL", FMT_SEL },
	{ "FMT2_SEL", FMT2_SEL }, { "FMT5_SEL", 0x0080 },
	{ "FBC_CTL1", IMGO_FBC_CTL1 }, { "WFBC_EN", IMGO_WFBC_EN },
	{ "MOD_EN", MOD_EN }, { "MOD2_EN", 0x0004 }, { "MOD3_EN", 0x0008 },
	{ "MOD4_EN", 0x000c }, { "MOD5_EN", MOD5_EN }, { "MOD6_EN", 0x0014 },
	{ "DMA_SOFT_RST_STAT", DMA_IDLE },
};

static const struct cp9_reg imgo_program[] = {
	{ SEL2, IMGO_SEL_MASK, 0 },
	/* Front preview CQ: 20261203-180357-cp5-am1/exp1_pipe0_f01.bin, sub #12. */
	{ FMT_SEL, 0x00000f03, 0x00000103 },
	{ FMT2_SEL, 0x000000ff, 0x000000bf },
	{ IMGO_BASE, U32_MAX, SLOT_IOVA },
	{ 0x4764, U32_MAX, 0 }, { 0x4768, U32_MAX, 0 }, { 0x476c, U32_MAX, 0 },
	{ 0x4770, U32_MAX, IMGO_ROW_BYTES - 1 }, { 0x4774, U32_MAX, IMGO_ROWS - 1 },
	{ 0x4778, U32_MAX, IMGO_ROW_BYTES }, { IMGO_LOW_LATENCY, GENMASK(15, 0), 0xffff },
	{ GRAB_X, U32_MAX, PIXEL_GRAB_X }, { GRAB_Y, U32_MAX, PIXEL_GRAB_Y },
	/* Same record, sub #9. Keep the established TG write separate. */
	{ MOD_EN, TG_ENABLE | SEP_ENABLE, TG_ENABLE | SEP_ENABLE },
};

static const struct cp9_reg latch_regs[] = {
	{ GRAB_X, U32_MAX, 0x00100002 },
	{ GRAB_Y, U32_MAX, 0x000c0002 },
	{ IMGO_BASE, U32_MAX, SLOT_IOVA },
	{ 0x4764, U32_MAX, 0 },
	{ 0x4768, U32_MAX, 0x40 },
	{ 0x476c, U32_MAX, 0 },
	{ 0x4770, U32_MAX, 0x3f },
	{ 0x4774, U32_MAX, 7 },
	{ 0x4778, U32_MAX, 0x80 },
	{ MOD_EN, TG_ENABLE, TG_ENABLE },
};

/* ISP7SP mtk_cam-dmadbg.h: dbg_IMGO_R1, excluding the CRC-enable entry. */
static const u32 imgo_debug_selectors[] = {
	0x00000017, 0x00000117, 0x00000217, 0x00000317,
	0x00000817, 0x00010717, 0x00030717, 0x00000087,
	0x000000aa, 0x000000ab, 0x000012c0, 0x000012c1,
};

/* MT6878 vendor mtk-smi.c: command setup, port-5 OSTD/NONSEC_CON and
 * the two SMI_LARB_STAT words checked before clock disable on suspend.
 * This read allowlist is separate from the existing cold/arm/drain reads.
 */
static const struct {
	const char *name;
	u16 off;
} imgo_larb_regs[] = {
	{ "OSTDL_P5", 0x214 }, { "CMD_THRT_CON", 0x024 },
	{ "SW_FLAG", 0x040 }, { "DISABLE_ULTRA", 0x070 },
	{ "NONSEC_CON_P5", PORT_CON - LARB16_BASE },
	{ "STAT", 0x000 }, { "INT_STAT", 0x500 },
	{ "OSTD_P5", PORT_OSTD - LARB16_BASE },
	{ "INT_OSTD_P5", PORT_INT_OSTD - LARB16_BASE },
};

static bool cp10_debug_selector_allowed(u32 value)
{
	unsigned int i;

	/* The stock CRC-only debug setup leaves the mux fields zero. */
	if (!value)
		return true;
	for (i = 0; i < ARRAY_SIZE(imgo_debug_selectors); i++)
		if (value == imgo_debug_selectors[i])
			return true;
	return false;
}

static bool cp9_raw_address(u32 addr)
{
	return addr >= RAW_OUT && addr < RAW_IN + SZ_32K && !(addr & 3);
}

static u32 cp9_write_mask(u32 addr)
{
	unsigned int i, off;

	if (!cp9_raw_address(addr))
		return 0;
	off = addr & (SZ_32K - 1);
	if (off == MISC)
		return DB_EN | DB_FORCE;
	if (addr >= RAW_IN)
		return 0;
	if (off == DMA_DBG_SEL)
		return DMA_DBG_MUX;
	if (off == PATH)
		return TG_DB_DIS;
	if (off == VF_CON || off == SEN_MODE)
		return TG_ENABLE;
	if (off == MOD5_EN)
		return IMGO_ENABLE;
	for (i = 0; i < ARRAY_SIZE(imgo_program); i++)
		if (imgo_program[i].off == off)
			return imgo_program[i].mask;
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++)
		if (latch_regs[i].off == off)
			return latch_regs[i].mask;
	return 0;
}

static bool cp9_read_allowed(u32 addr)
{
	unsigned int i, off;

	if (addr == PORT_CON || addr == PORT_OSTD || addr == PORT_INT_OSTD)
		return true;
	if (!cp9_raw_address(addr))
		return false;
	if (cp9_write_mask(addr) || cp9_write_mask(RAW_OUT + (addr & (SZ_32K - 1))))
		return true;
	off = addr & (SZ_32K - 1);
	for (i = 0; i < ARRAY_SIZE(imgo_cold_regs); i++)
		if (off == imgo_cold_regs[i].off)
			return true;
	switch (off) {
	case 0x0004: case 0x0008: case 0x000c: case MOD5_EN: case 0x0014:
	case SW_CTL: case INT_EN: case CQ_EN: case CQ_SUB_EN: case DMA_IDLE:
	case CQ_THR0_CTL: case CQ_SUB_THR0_CTL:
	case FRAME_SIZE: case TG_STATE: case SOF_COUNT:
	case IMGO_ERR_STAT:
	case DMA_DBG_SEL: case DMA_DBG_PORT:
	case MOD5_REQ_STATUS: case MOD5_RDY_STATUS:
		return true;
	default:
		return false;
	}
}

/* The production ISR reads INT_STATUS through INT8_STATUS. Their clear
 * semantics and the DMA_ERR_CTRL clear mode are unqualified. Keep these
 * outside the ordinary read allowlist.
 */
static const u16 imgo_final_status[] = {
	DMA_ERR_CTRL, 0x0104, 0x0114, 0x0124, 0x0134, 0x0144, 0x0154, 0x0164, 0x0174,
};

static void cp10_terminal_status(struct cp9 *p)
{
	unsigned int i;

	if (!p->imgo_diagnostics)
		return;
	for (i = 0; i < ARRAY_SIZE(imgo_final_status); i++) {
		u16 off = imgo_final_status[i];
		u32 outer = p->ops->read(p, RAW_OUT + off);
		u32 inner = p->ops->read(p, RAW_IN + off);

		pr_info("imgo_diag stage=terminal offset=0x%04x outer=0x%08x inner=0x%08x\n",
			off, outer, inner);
	}
}

static u32 cp9_read(struct cp9 *p, u32 addr)
{
	return cp9_read_allowed(addr) ? p->ops->read(p, addr) : U32_MAX;
}

static bool cp9_port_translated(struct cp9 *p)
{
	return (cp9_read(p, PORT_CON) & PORT_MASK) == BIT(0);
}

static bool cp9_writer_off(struct cp9 *p)
{
	return !cp9_read(p, RAW_OUT + MOD5_EN) && !cp9_read(p, RAW_IN + MOD5_EN);
}

static void cp10_debug_snapshot(struct cp9 *p, const char *stage);

static void cp10_error_status(struct cp9 *p, const char *stage)
{
	u32 outer = cp9_read(p, RAW_OUT + IMGO_ERR_STAT);
	u32 inner = cp9_read(p, RAW_IN + IMGO_ERR_STAT);
	u32 errors = (outer | inner) & IMGO_ERR_MASK;
	bool first = errors && !p->imgo_errors;

	p->imgo_errors |= errors;
	pr_info("imgo_error stage=%s offset=0x4794 outer=0x%08x inner=0x%08x error_bits=0x%04x accumulated=0x%08x\n",
		stage, outer, inner, errors, p->imgo_errors);
	if (first)
		cp10_debug_snapshot(p, "first-error");
}

static int cp10_check_pool(struct cp9 *p, u8 *image, u8 *scratch,
			    void (*copy)(struct cp9 *, void *, unsigned int, size_t))
{
	bool tail_ok = true, guards_ok = true;
	unsigned int off = 0, end = POOL_OFFSET + IMGO_IMAGE_BYTES;
	unsigned int limit = POOL_OFFSET + SLOT_BYTES;
	unsigned int row;
	int ret = 0;

	for (; off < POOL_BYTES; ) {
		unsigned int bytes;
		const u8 *bad;

		if (p->imgo_frame && off == POOL_OFFSET)
			off = end;
		bytes = min_t(unsigned int, SZ_4K, POOL_BYTES - off);
		/* Check the short mapped tail independently of the physical guards. */
		if (off >= POOL_OFFSET && off < limit)
			bytes = min(bytes, limit - off);
		if (!p->imgo_frame && off >= POOL_OFFSET && off < end)
			bytes = min(bytes, end - off);
		copy(p, scratch, off, bytes);
		bad = memchr_inv(scratch, FILL, bytes);
		if (bad) {
			pr_err("imgo_sentinel_changed pool_offset=%#tx\n", off + (bad - scratch));
			if (off >= end && off < limit)
				tail_ok = false;
			else
				guards_ok = false;
		}
		off += bytes;
		cond_resched();
	}
	if (!tail_ok || !guards_ok)
		ret = -EUCLEAN;
	if (p->imgo_frame && !ret) {
		if (p->ops->faulted(p))
			ret = -EIO;
		else {
			copy(p, image, POOL_OFFSET, IMGO_IMAGE_BYTES);
			for (row = 0; row < IMGO_ROWS; row++)
				if (memchr_inv(image + row * IMGO_ROW_BYTES, FILL, IMGO_ROW_BYTES))
					p->imgo_changed_rows++;
		}
	}
	pr_info("imgo_buffer image_expected=%u image_copied=%u image_changed=%u changed_rows=%u tail_bytes=%u tail_intact=%u physical_guards_intact=%u\n",
		p->imgo_frame, p->imgo_frame && !ret, !!p->imgo_changed_rows,
		p->imgo_changed_rows, SLOT_BYTES - IMGO_IMAGE_BYTES, tail_ok, guards_ok);
	return ret;
}

static bool cp10_error_may_release(struct cp9 *p)
{
	return p->err_release && !(p->imgo_errors & ~p->ops->imgo_flow_errors);
}

static void cp9_pixel_word(u32 address, u32 value, u32 expected, u32 mask)
{
	pr_info("pixel_word addr=0x%08x value=0x%08x expected=0x%08x mask=0x%08x\n",
		address, value, expected, mask);
}

static int cp9_pixel_fail(struct cp9 *p, const char *step, u32 address, int ret)
{
	if (p->pixel_setup && !p->pixel_first) {
		p->pixel_first = step;
		p->pixel_address = address;
		pr_err("pixel_refusal first=%s addr=0x%08x result=%d\n", step, address, ret);
		if (p->ops->report_seninf)
			p->ops->report_seninf(p);
	}
	return ret;
}

static int cp9_pixel_bad_word(struct cp9 *p, const char *step, u32 address,
			      u32 value, u32 expected, u32 mask, int ret)
{
	if (p->pixel_setup && !p->pixel_first)
		cp9_pixel_word(address, value, expected, mask);
	return cp9_pixel_fail(p, step, address, ret);
}

static int cp9_write_ready(struct cp9 *p)
{
	u32 value;

	if (p->ops->faulted(p)) {
		if (p->pixel_setup)
			pr_info("pixel_status condition=owner_fault value=1 expected=0\n");
		return cp9_pixel_fail(p, "raw-write-owner-fault", 0, -EIO);
	}
	value = cp9_read(p, PORT_CON);
	if ((value & PORT_MASK) != BIT(0))
		return cp9_pixel_bad_word(p, "raw-write-port", PORT_CON, value, BIT(0), PORT_MASK, -EIO);
	value = cp9_read(p, RAW_OUT + MOD5_EN);
	if (value & ~(p->imgo_started ? IMGO_ENABLE : 0))
		return cp9_pixel_bad_word(p, "raw-write-writer", RAW_OUT + MOD5_EN, value, 0, U32_MAX, -EIO);
	value = cp9_read(p, RAW_IN + MOD5_EN);
	if (value & ~(p->imgo_started ? IMGO_ENABLE : 0))
		return cp9_pixel_bad_word(p, "raw-write-writer", RAW_IN + MOD5_EN, value, 0, U32_MAX, -EIO);
	return 0;
}

static int cp9_write(struct cp9 *p, u32 addr, u32 mask, u32 value)
{
	u32 allowed = cp9_write_mask(addr);
	u32 off = addr & (SZ_32K - 1);
	bool imgo_control = off == MOD5_EN || off == MISC || off == PATH ||
			    off == SEN_MODE || off == VF_CON;
	bool imgo_stop = p->imgo_stopping && imgo_control &&
			 ((off != MOD5_EN && off != SEN_MODE && off != VF_CON) || !value);
	u32 previous;
	int ret;

	if (addr == RAW_OUT + DMA_DBG_SEL) {
		if (!p->imgo_diagnostics || !p->translated || mask != allowed ||
		    !cp10_debug_selector_allowed(value))
			return -EPERM;
		/* Match the GPL dump helper. Preserve CRC enable and do not echo
		 * arbiter status bits 31:30 back into the selector.
		 */
		previous = cp9_read(p, addr);
		return p->ops->write(p, addr, (previous & DMA_DBG_CRC_EN) | value);
	}

	if (!p->translated || !mask || mask & ~allowed || value & ~mask ||
	    (off == MOD_EN && (mask & SEP_ENABLE) && !p->imgo_trial) ||
	    (off == MOD5_EN && !p->imgo_started) ||
	    (p->imgo_started && !imgo_control)) {
		if (p->pixel_setup)
			pr_info("pixel_status condition=raw-write-allowlist translated=%u addr=0x%08x value=0x%08x mask=0x%08x allowed=0x%08x\n",
				p->translated, addr, value, mask, allowed);
		return cp9_pixel_fail(p, "raw-write-allowlist", addr, -EPERM);
	}
	/* A loss detected during probing still permits shutting CMOS/VF off. */
	if (!imgo_stop && ((addr != RAW_OUT + VF_CON && addr != RAW_OUT + SEN_MODE) || value)) {
		ret = cp9_write_ready(p);
		if (ret)
			return ret;
	}
	previous = cp9_read(p, addr);
	ret = p->ops->write(p, addr, (previous & ~mask) | value);
	if (ret)
		return cp9_pixel_bad_word(p, "raw-write-backend", addr, previous, value, mask, ret);
	return 0;
}

static int cp10_larb_snapshot(struct cp9 *p, const char *stage)
{
	unsigned int i;

	/* The translation gate follows lease arm and the PD14/LARB16 holds.
	 * Those holds survive faults and are dropped only after successful unmap.
	 */
	if (!p->translated) {
		pr_info("imgo_larb16 stage=%s refused=no-armed-lease\n", stage);
		return -EPERM;
	}
	for (i = 0; i < ARRAY_SIZE(imgo_larb_regs); i++) {
		u16 off = imgo_larb_regs[i].off;
		u32 value = p->ops->read(p, LARB16_BASE + off);

		pr_info("imgo_larb16 stage=%s reg=%s offset=0x%03x value=0x%08x\n",
			stage, imgo_larb_regs[i].name, off, value);
	}
	return 0;
}

static void cp10_debug_snapshot(struct cp9 *p, const char *stage)
{
	static const u16 status[] = { MOD5_REQ_STATUS, MOD5_RDY_STATUS };
	u32 saved;
	unsigned int i;
	int ret = 0;

	cp10_larb_snapshot(p, stage);
	for (i = 0; i < ARRAY_SIZE(status); i++) {
		u32 outer = cp9_read(p, RAW_OUT + status[i]);
		u32 inner = cp9_read(p, RAW_IN + status[i]);

		pr_info("imgo_diag stage=%s offset=0x%04x outer=0x%08x inner=0x%08x\n",
			stage, status[i], outer, inner);
	}

	saved = cp9_read(p, RAW_OUT + DMA_DBG_SEL) & DMA_DBG_MUX;
	if (!cp10_debug_selector_allowed(saved) || cp9_write_ready(p)) {
		pr_info("imgo_diag stage=%s debug_skipped saved=0x%06x\n", stage, saved);
		return;
	}
	for (i = 0; i < ARRAY_SIZE(imgo_debug_selectors); i++) {
		u32 sel = imgo_debug_selectors[i];
		u32 sel_outer, sel_inner, outer, inner;

		ret = cp9_write(p, RAW_OUT + DMA_DBG_SEL, DMA_DBG_MUX, sel);
		if (ret)
			break;
		sel_outer = cp9_read(p, RAW_OUT + DMA_DBG_SEL);
		sel_inner = cp9_read(p, RAW_IN + DMA_DBG_SEL);
		outer = cp9_read(p, RAW_OUT + DMA_DBG_PORT);
		inner = cp9_read(p, RAW_IN + DMA_DBG_PORT);
		pr_info("imgo_diag stage=%s selector=0x%06x sel_outer=0x%08x sel_inner=0x%08x outer=0x%08x inner=0x%08x\n",
			stage, sel, sel_outer, sel_inner, outer, inner);
	}
	pr_info("imgo_diag stage=%s saved=0x%06x select_result=%d restore_result=%d\n",
		stage, saved, ret, cp9_write(p, RAW_OUT + DMA_DBG_SEL, DMA_DBG_MUX, saved));
}

static int cp9_teardown_status(struct cp9 *p, const char *check, int ret)
{
	pr_info("teardown check=%s status=%s result=%d\n", check, ret ? "fail" : "pass", ret);
	if (ret && !p->teardown_first)
		p->teardown_first = check;
	return ret;
}

static int cp9_teardown_word(struct cp9 *p, const char *check, u32 addr,
			     u32 value, u32 expected, u32 mask)
{
	int ret = (value & mask) == expected ? 0 : -EIO;

	pr_info("teardown_word check=%s addr=0x%08x value=0x%08x expected=0x%08x mask=0x%08x status=%s\n",
		check, addr, value, expected, mask, ret ? "fail" : "pass");
	if (ret && !p->teardown_first)
		p->teardown_first = check;
	return ret;
}

struct cp9_cold_check {
	const char *name;
	u32 address, mask, expected;
};

/* The frame subset is shared with the live VF/writer quiescence checks. */
enum {
	CP9_FRAME_FIRST = 2,
	CP9_FRAME_COUNT = 8,
};

#define CP9_ZERO_WORD(view, base, reg) { view "_" #reg, base + reg, U32_MAX, 0 }
#define CP9_ZERO_MASK(view, base, reg, bits) { view "_" #reg, base + reg, bits, 0 }

static const struct cp9_cold_check cp9_cold_checks[] = {
	{ "outer_SW_CTL", RAW_OUT + SW_CTL, U32_MAX, 2 },
	{ "outer_DMA_SOFT_RST_STAT", RAW_OUT + DMA_IDLE, U32_MAX, 0x37ffffff },
	CP9_ZERO_MASK("outer", RAW_OUT, SEN_MODE, BIT(0)),
	CP9_ZERO_MASK("inner", RAW_IN, SEN_MODE, BIT(0)),
	CP9_ZERO_MASK("outer", RAW_OUT, VF_CON, BIT(0)),
	CP9_ZERO_MASK("inner", RAW_IN, VF_CON, BIT(0)),
	CP9_ZERO_MASK("outer", RAW_OUT, TG_STATE, BIT(0)),
	CP9_ZERO_MASK("inner", RAW_IN, TG_STATE, BIT(0)),
	CP9_ZERO_WORD("outer", RAW_OUT, MOD5_EN),
	CP9_ZERO_WORD("inner", RAW_IN, MOD5_EN),
	{ "port5_OSTD", PORT_OSTD, U32_MAX, 0 },
	{ "port5_INT_OSTD", PORT_INT_OSTD, U32_MAX, 0 },
	CP9_ZERO_WORD("outer", RAW_OUT, MOD_EN),
	{ "outer_MOD2_EN", RAW_OUT + 0x0004, U32_MAX, 0 },
	{ "outer_MOD3_EN", RAW_OUT + 0x0008, U32_MAX, 0 },
	{ "outer_MOD4_EN", RAW_OUT + 0x000c, U32_MAX, 0 },
	{ "outer_MOD6_EN", RAW_OUT + 0x0014, U32_MAX, 0 },
	CP9_ZERO_WORD("outer", RAW_OUT, INT_EN),
	{ "outer_CQ_EN", RAW_OUT + CQ_EN, U32_MAX, 0x14 },
	{ "outer_CQ_SUB_EN", RAW_OUT + CQ_SUB_EN, U32_MAX, 0x10 },
	CP9_ZERO_MASK("outer", RAW_OUT, CQ_THR0_CTL, BIT(0)),
	CP9_ZERO_MASK("outer", RAW_OUT, CQ_SUB_THR0_CTL, BIT(0)),
	CP9_ZERO_WORD("inner", RAW_IN, MOD_EN),
	{ "inner_MOD2_EN", RAW_IN + 0x0004, U32_MAX, 0 },
	{ "inner_MOD3_EN", RAW_IN + 0x0008, U32_MAX, 0 },
	{ "inner_MOD4_EN", RAW_IN + 0x000c, U32_MAX, 0 },
	{ "inner_MOD6_EN", RAW_IN + 0x0014, U32_MAX, 0 },
	CP9_ZERO_WORD("inner", RAW_IN, INT_EN),
	{ "inner_CQ_EN", RAW_IN + CQ_EN, U32_MAX, 0x14 },
	{ "inner_CQ_SUB_EN", RAW_IN + CQ_SUB_EN, U32_MAX, 0x10 },
	CP9_ZERO_MASK("inner", RAW_IN, CQ_THR0_CTL, BIT(0)),
	CP9_ZERO_MASK("inner", RAW_IN, CQ_SUB_THR0_CTL, BIT(0)),
};

#undef CP9_ZERO_MASK
#undef CP9_ZERO_WORD

static void cp9_snapshot(struct cp9 *p, const struct cp9_cold_check *checks,
			 u32 *values, unsigned int count)
{
	unsigned int i;

	for (i = 0; i < count; i++)
		values[i] = cp9_read(p, checks[i].address);
}

static unsigned int cp9_first_mismatch(const struct cp9_cold_check *checks,
				       const u32 *values, unsigned int count)
{
	unsigned int i;

	for (i = 0; i < count; i++)
		if ((values[i] & checks[i].mask) != checks[i].expected)
			return i;
	return count;
}

static bool cp9_frames_idle(struct cp9 *p, const char *step)
{
	const struct cp9_cold_check *checks = cp9_cold_checks + CP9_FRAME_FIRST;
	u32 values[CP9_FRAME_COUNT];
	unsigned int first, i;

	cp9_snapshot(p, checks, values, ARRAY_SIZE(values));
	first = cp9_first_mismatch(checks, values, ARRAY_SIZE(values));
	if (first == ARRAY_SIZE(values))
		return true;
	if (step && p->pixel_setup && !p->pixel_first) {
		for (i = 0; i < ARRAY_SIZE(values); i++)
			cp9_pixel_word(checks[i].address, values[i], checks[i].expected, checks[i].mask);
		cp9_pixel_fail(p, step, checks[first].address, -EIO);
	}
	return false;
}

static bool cp9_no_frames(struct cp9 *p)
{
	return cp9_frames_idle(p, NULL);
}

static bool cp9_pixel_ready(struct cp9 *p, const char *step)
{
	u32 port;

	if (p->ops->faulted(p)) {
		if (p->pixel_setup)
			pr_info("pixel_status condition=owner_fault value=1 expected=0\n");
		cp9_pixel_fail(p, step, 0, -EIO);
		return false;
	}
	port = cp9_read(p, PORT_CON);
	if ((port & PORT_MASK) != BIT(0)) {
		cp9_pixel_bad_word(p, step, PORT_CON, port, BIT(0), PORT_MASK, -EIO);
		return false;
	}
	return cp9_frames_idle(p, step);
}

static int cp9_cold(struct cp9 *p)
{
	u32 values[ARRAY_SIZE(cp9_cold_checks)];
	unsigned int first, i;

	cp9_snapshot(p, cp9_cold_checks, values, ARRAY_SIZE(values));
	first = cp9_first_mismatch(cp9_cold_checks, values, ARRAY_SIZE(values));
	if (first < ARRAY_SIZE(values)) {
		p->cold_first = cp9_cold_checks[first].name;
		pr_err("cold_refusal first=%s samples=%zu\n", p->cold_first, ARRAY_SIZE(values));
	} else {
		p->cold_first = NULL;
		pr_info("cold_accept samples=%zu\n", ARRAY_SIZE(values));
	}
	for (i = 0; i < ARRAY_SIZE(values); i++) {
		const struct cp9_cold_check *check = &cp9_cold_checks[i];

		pr_info("cold_sample check=%s addr=0x%08x value=0x%08x expected=0x%08x mask=0x%08x\n",
			check->name, check->address, values[i], check->expected, check->mask);
	}
	return p->cold_first ? -EBUSY : 0;
}

/* Executed with the owner's state and fault locks held. Only four MMIO reads. */
static int cp9_arm_read_only(void *data)
{
	struct cp9 *p = data;
	u32 outer_vf = cp9_read(p, RAW_OUT + VF_CON);
	u32 inner_vf = cp9_read(p, RAW_IN + VF_CON);
	u32 outer_imgo = cp9_read(p, RAW_OUT + MOD5_EN);
	u32 inner_imgo = cp9_read(p, RAW_IN + MOD5_EN);

	return ((outer_vf | inner_vf) & BIT(0)) || outer_imgo || inner_imgo ? -EBUSY : 0;
}

static int cp9_toggle_tg_db(struct cp9 *p)
{
	int ret = cp9_write(p, RAW_OUT + PATH, TG_DB_DIS, TG_DB_DIS);

	return ret ?: cp9_write(p, RAW_OUT + PATH, TG_DB_DIS, 0);
}

static int cp9_latch_load(struct cp9 *p)
{
	int ret;

	ret = cp9_write(p, RAW_OUT + MISC, DB_EN, 0);
	if (!ret)
		ret = cp9_write(p, RAW_OUT + MISC, DB_EN, DB_EN);
	if (!ret)
		ret = cp9_write(p, RAW_OUT + MISC, DB_FORCE, DB_FORCE);
	if (!ret)
		ret = cp9_write(p, RAW_IN + MISC, DB_FORCE, DB_FORCE);
	return ret ?: cp9_toggle_tg_db(p);
}

struct cp9_saved {
	u32 outer[ARRAY_SIZE(latch_regs)], inner[ARRAY_SIZE(latch_regs)];
	u32 misc_out, misc_in, path_out, path_in;
};

static int cp9_saved_refusal(struct cp9 *p, const struct cp9_saved *s,
			     const char *step, u32 address, unsigned int pairs)
{
	unsigned int i;

	if (p->pixel_setup) {
		cp9_pixel_word(RAW_OUT + MISC, s->misc_out, 0, DB_FORCE);
		cp9_pixel_word(RAW_IN + MISC, s->misc_in, 0, DB_FORCE);
		cp9_pixel_word(RAW_OUT + PATH, s->path_out, s->path_out, U32_MAX);
		cp9_pixel_word(RAW_IN + PATH, s->path_in, s->path_out, U32_MAX);
		for (i = 0; i < pairs; i++) {
			cp9_pixel_word(RAW_OUT + latch_regs[i].off, s->outer[i], s->outer[i], U32_MAX);
			cp9_pixel_word(RAW_IN + latch_regs[i].off, s->inner[i], s->outer[i], U32_MAX);
		}
	}
	return cp9_pixel_fail(p, step, address, -EBUSY);
}

static int cp9_save(struct cp9 *p, struct cp9_saved *s)
{
	unsigned int i;

	s->misc_out = cp9_read(p, RAW_OUT + MISC);
	s->misc_in = cp9_read(p, RAW_IN + MISC);
	s->path_out = cp9_read(p, RAW_OUT + PATH);
	s->path_in = cp9_read(p, RAW_IN + PATH);
	if (s->path_out != s->path_in)
		return cp9_saved_refusal(p, s, "save-path-pair", RAW_IN + PATH, 0);
	if ((s->misc_out | s->misc_in) & DB_FORCE)
		return cp9_saved_refusal(p, s, "save-misc-force",
					(s->misc_out & DB_FORCE ? RAW_OUT : RAW_IN) + MISC, 0);
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++) {
		s->outer[i] = cp9_read(p, RAW_OUT + latch_regs[i].off);
		s->inner[i] = cp9_read(p, RAW_IN + latch_regs[i].off);
		/* We can restore the inner view by replaying the saved outer set. */
		if (s->outer[i] != s->inner[i])
			return cp9_saved_refusal(p, s, "save-register-pair", RAW_IN + latch_regs[i].off, i + 1);
	}
	return 0;
}

static int cp9_restore(struct cp9 *p, const struct cp9_saved *s,
		       unsigned int written, const char *check)
{
	unsigned int i;
	int ret, result = 0;

	for (i = 0; i < ARRAY_SIZE(latch_regs); i++) {
		const struct cp9_reg *r = &latch_regs[i];

		if (!(written & BIT(i)))
			continue;
		ret = cp9_write(p, RAW_OUT + r->off, r->mask, s->outer[i] & r->mask);
		result = result ?: ret;
	}
	ret = cp9_latch_load(p);
	result = result ?: ret;
	ret = cp9_write(p, RAW_OUT + MISC, DB_EN | DB_FORCE, s->misc_out & DB_EN);
	result = result ?: ret;
	ret = cp9_write(p, RAW_IN + MISC, DB_EN | DB_FORCE, s->misc_in & DB_EN);
	result = result ?: ret;
	ret = cp9_write(p, RAW_OUT + PATH, TG_DB_DIS, s->path_out & TG_DB_DIS);
	result = result ?: ret;
	if (result)
		cp9_teardown_status(p, check, result);
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++) {
		u32 off = latch_regs[i].off;

		ret = cp9_teardown_word(p, check, RAW_OUT + off,
					cp9_read(p, RAW_OUT + off), s->outer[i], U32_MAX);
		result = result ?: ret;
		ret = cp9_teardown_word(p, check, RAW_IN + off,
					cp9_read(p, RAW_IN + off), s->inner[i], U32_MAX);
		result = result ?: ret;
	}
	ret = cp9_teardown_word(p, check, RAW_OUT + MISC,
				cp9_read(p, RAW_OUT + MISC), s->misc_out, U32_MAX);
	result = result ?: ret;
	ret = cp9_teardown_word(p, check, RAW_IN + MISC,
				cp9_read(p, RAW_IN + MISC), s->misc_in, U32_MAX);
	result = result ?: ret;
	ret = cp9_teardown_word(p, check, RAW_OUT + PATH,
				cp9_read(p, RAW_OUT + PATH), s->path_out, U32_MAX);
	result = result ?: ret;
	ret = cp9_teardown_word(p, check, RAW_IN + PATH,
				cp9_read(p, RAW_IN + PATH), s->path_in, U32_MAX);
	return cp9_teardown_status(p, check, result ?: ret);
}

static int cp9_latch(struct cp9 *p)
{
	struct cp9_saved s;
	u32 values[ARRAY_SIZE(latch_regs)], v;
	unsigned int i, written = 0;
	int ret, restore;

	ret = cp9_save(p, &s);
	if (ret)
		return ret;
	if (!cp9_no_frames(p))
		return -EBUSY;
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++) {
		const struct cp9_reg *r = &latch_regs[i];

		v = r->pattern;
		/* Vary the small extent/offset patterns if reset already matches. */
		if (r->mask == U32_MAX && (r->off == GRAB_X || r->off == GRAB_Y ||
		    r->off == 0x4768 || (r->off >= 0x4770 && r->off <= 0x4778)) &&
		    v == s.outer[i])
			v ^= BIT(1);
		values[i] = (s.outer[i] & ~r->mask) | v;
		if (values[i] != s.inner[i])
			p->latch_before |= BIT(i);
		written |= BIT(i);
		ret = cp9_write(p, RAW_OUT + r->off, r->mask, v);
		if (ret || cp9_read(p, RAW_OUT + r->off) != values[i]) {
			ret = ret ?: -EIO;
			goto restore;
		}
	}
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++)
		if ((p->latch_before & BIT(i)) &&
		    cp9_read(p, RAW_IN + latch_regs[i].off) == values[i])
			p->latch_early |= BIT(i);
	ret = cp9_latch_load(p);
	if (ret)
		goto restore;
	for (i = 0; i < ARRAY_SIZE(latch_regs); i++)
		if (cp9_read(p, RAW_IN + latch_regs[i].off) == values[i])
			p->latch_after |= BIT(i);
	/* The latch probe reports mismatches, but only a latched TG may run. */
	if ((p->latch_after & p->latch_before) != p->latch_before)
		ret = -EIO;
restore:
	restore = cp9_restore(p, &s, written, "latch-restore");
	if (restore)
		p->pinned = true;
	return ret ?: restore;
}

static int cp9_frames(struct cp9 *p)
{
	ktime_t begin = p->ops->now(p), next = begin;
	ktime_t cutoff = ktime_add_ms(begin, 320), now;
	u32 start = cp9_read(p, RAW_OUT + SOF_COUNT);
	struct cp9_frame_sample sample;
	unsigned int poll;

	for (poll = 0; poll < 320; poll++) {
		if (p->ops->faulted(p) || !cp9_port_translated(p) || !cp9_writer_off(p))
			return -EIO;
		now = p->ops->now(p);
		if (ktime_compare(now, cutoff) >= 0)
			break;
		sample.sof = cp9_read(p, RAW_OUT + SOF_COUNT);
		p->frames = (u8)(sample.sof - start);
		p->frame_size = cp9_read(p, RAW_OUT + FRAME_SIZE);
		p->tg_state = cp9_read(p, RAW_OUT + TG_STATE);
		if (ktime_compare(now, next) >= 0) {
			sample.size = p->frame_size;
			sample.state = p->tg_state;
			sample.vf = cp9_read(p, RAW_IN + VF_CON);
			p->ops->report_hops(p, ktime_ms_delta(now, begin), false, &sample);
			next = ktime_add_ms(now, 40);
		}
		if (p->frames >= 9 || (p->frames >= 2 &&
		    (p->frame_size >> 16) && (p->frame_size & 0xffff)))
			break;
		p->ops->pause(p);
	}
	/* Sample the end of the window while the stream and receiver holds still exist. */
	if (p->ops->faulted(p) || !cp9_port_translated(p) || !cp9_writer_off(p))
		return -EIO;
	now = p->ops->now(p);
	sample.sof = cp9_read(p, RAW_OUT + SOF_COUNT);
	sample.size = cp9_read(p, RAW_OUT + FRAME_SIZE);
	sample.state = cp9_read(p, RAW_OUT + TG_STATE);
	sample.vf = cp9_read(p, RAW_IN + VF_CON);
	p->frames = (u8)(sample.sof - start);
	p->frame_size = sample.size;
	p->tg_state = sample.state;
	p->ops->report_hops(p, ktime_ms_delta(now, begin), true, &sample);
	if (p->frames < 2)
		return -ETIMEDOUT;
	return p->frame_size == PIXEL_FRAME_SIZE ? 0 : -ERANGE;
}

static int cp9_wait_idle(struct cp9 *p, const char *check);

static int cp9_wait_tg_idle(struct cp9 *p)
{
	ktime_t start = p->ops->now(p), cutoff = ktime_add_ms(start, TG_STOP_MS);
	u32 state = U32_MAX, port = U32_MAX;
	unsigned int samples = 0;
	int ret = -ETIMEDOUT, fault = 0;

	while (samples < TG_STOP_MS && ktime_before(p->ops->now(p), cutoff)) {
		fault = p->ops->faulted(p);
		if (!fault)
			port = cp9_read(p, PORT_CON);
		if (fault || (port & PORT_MASK) != BIT(0)) {
			ret = -EIO;
			break;
		}
		state = cp9_read(p, RAW_OUT + TG_STATE);
		samples++;
		if ((state & TG_IDLE_MASK) == TG_IDLE) {
			ret = 0;
			break;
		}
		p->ops->pause(p);
	}
	pr_info("teardown_tg_idle state=0x%08x expected=0x%04x mask=0x%04x port=0x%08x fault=%d samples=%u elapsed_ms=%lld\n",
		state, (u32)TG_IDLE, (u32)TG_IDLE_MASK, port, fault, samples,
		ktime_ms_delta(p->ops->now(p), start));
	return cp9_teardown_status(p, "tg-idle", ret);
}

static int cp9_teardown_write(struct cp9 *p, const char *check,
			      u32 addr, u32 mask, u32 value)
{
	int ret = cp9_write(p, addr, mask, value);
	int verify;

	if (ret)
		cp9_teardown_status(p, check, ret);
	verify = cp9_teardown_word(p, check, addr, cp9_read(p, addr), value, mask);
	return ret ?: verify;
}

static int cp9_stop_tg(struct cp9 *p)
{
	int ret, cmos;

	ret = cp9_teardown_write(p, "vf-off", RAW_OUT + VF_CON, TG_ENABLE, 0);
	if (!ret)
		ret = cp9_teardown_write(p, "tg-db-disable", RAW_OUT + PATH, TG_DB_DIS, TG_DB_DIS);
	if (!ret)
		ret = cp9_teardown_write(p, "tg-db-enable", RAW_OUT + PATH, TG_DB_DIS, 0);
	if (!ret)
		ret = cp9_wait_tg_idle(p);
	/* Always attempt to turn off CMOS. A failed stop still retains the lease. */
	cmos = cp9_teardown_write(p, "cmos-off", RAW_OUT + SEN_MODE, TG_ENABLE, 0);
	return ret ?: cmos;
}

static int cp9_pixel_tg_readback(struct cp9 *p)
{
	static const struct {
		u32 offset, expected;
	} checks[] = {
		{ GRAB_X, PIXEL_GRAB_X }, { GRAB_Y, PIXEL_GRAB_Y }, { MOD_EN, TG_ENABLE },
	};
	u32 values[ARRAY_SIZE(checks)];
	unsigned int i, j;

	for (i = 0; i < ARRAY_SIZE(checks); i++) {
		values[i] = cp9_read(p, RAW_IN + checks[i].offset);
		if (values[i] == checks[i].expected)
			continue;
		for (j = 0; j <= i; j++)
			cp9_pixel_word(RAW_IN + checks[j].offset, values[j], checks[j].expected, U32_MAX);
		return cp9_pixel_fail(p, "tg-inner-readback", RAW_IN + checks[i].offset, -EIO);
	}
	return 0;
}

static int cp9_pixel(struct cp9 *p)
{
	const unsigned int written = BIT(0) | BIT(1) | BIT(ARRAY_SIZE(latch_regs) - 1);
	struct cp9_saved s;
	u32 cmos, vf, outer_vf;
	bool route = false, sensor = false, tg_write = false;
	int ret, clean, result = 0;

	p->pixel_setup = true;
	ret = cp9_save(p, &s);
	if (ret) {
		p->pixel_setup = false;
		return ret;
	}
	cmos = cp9_read(p, RAW_OUT + SEN_MODE);
	vf = cp9_read(p, RAW_OUT + VF_CON);
	ret = cp9_write(p, RAW_OUT + GRAB_X, U32_MAX, PIXEL_GRAB_X);
	if (!ret)
		ret = cp9_write(p, RAW_OUT + GRAB_Y, U32_MAX, PIXEL_GRAB_Y);
	if (!ret)
		ret = cp9_write(p, RAW_OUT + MOD_EN, TG_ENABLE, TG_ENABLE);
	if (!ret)
		ret = cp9_latch_load(p);
	if (!ret)
		ret = cp9_pixel_tg_readback(p);
	if (ret)
		goto finish;
	route = true;
	ret = p->ops->route(p, true);
	if (ret) {
		cp9_pixel_fail(p, "route-on", 0, ret);
		goto finish;
	}
	sensor = true;
	ret = p->ops->sensor(p, true);
	if (ret) {
		cp9_pixel_fail(p, "sensor-on", 0, ret);
		goto finish;
	}
	tg_write = true;
	ret = cp9_write(p, RAW_OUT + SEN_MODE, TG_ENABLE, TG_ENABLE);
	if (!ret)
		ret = cp9_toggle_tg_db(p);
	if (!ret)
		ret = cp9_write(p, RAW_OUT + VF_CON, TG_ENABLE, TG_ENABLE);
	if (!ret) {
		outer_vf = cp9_read(p, RAW_OUT + VF_CON);
		pr_info("vf_start outer_vf=0x%08x\n", outer_vf);
		if (!(outer_vf & TG_ENABLE))
			ret = cp9_pixel_bad_word(p, "tg-outer-vf", RAW_OUT + VF_CON,
						  outer_vf, TG_ENABLE, TG_ENABLE, -EIO);
	}
	p->pixel_setup = false;
	if (!ret)
		ret = cp9_frames(p);
finish:
	p->pixel_setup = false;
	if (tg_write)
		result = cp9_stop_tg(p);
	if (sensor) {
		clean = cp9_teardown_status(p, "sensor-off", p->ops->sensor(p, false));
		result = result ?: clean;
	}
	if (route) {
		clean = cp9_teardown_status(p, "receiver-restore", p->ops->route(p, false));
		result = result ?: clean;
	}
	clean = cp9_wait_idle(p, "pixel-drain");
	result = result ?: clean;
	if (!result)
		result = cp9_restore(p, &s, written, "pixel-restore");
	clean = cp9_teardown_word(p, "sen-mode-restore", RAW_OUT + SEN_MODE,
				  cp9_read(p, RAW_OUT + SEN_MODE), cmos, U32_MAX);
	result = result ?: clean;
	clean = cp9_teardown_word(p, "vf-restore", RAW_OUT + VF_CON,
				  cp9_read(p, RAW_OUT + VF_CON), vf, U32_MAX);
	result = result ?: clean;
	if (result) {
		p->pinned = true;
		return ret ?: result;
	}
	return ret;
}

static int cp9_wait_idle(struct cp9 *p, const char *check)
{
	const struct cp9_cold_check *frame_checks = cp9_cold_checks + CP9_FRAME_FIRST;
	bool imgo = p->imgo_started || p->imgo_frame;
	unsigned int polls, quiet = 0;
	int fault = 0;

	for (polls = 0; polls < 20; polls++) {
		u32 frames[CP9_FRAME_COUNT], port, int_out, int_in, ostd, int_ostd;
		bool idle;

		if (imgo)
			cp10_error_status(p, check);
		fault |= p->ops->faulted(p);
		port = !imgo && fault ? U32_MAX : cp9_read(p, PORT_CON);
		if (!imgo && (fault || (port & PORT_MASK) != BIT(0))) {
			pr_info("teardown_drain check=%s sample=%u port=0x%08x fault=%d status=fail\n",
				check, polls + 1, port, fault);
			return cp9_teardown_status(p, check, -EIO);
		}
		cp9_snapshot(p, frame_checks, frames, ARRAY_SIZE(frames));
		int_out = cp9_read(p, RAW_OUT + INT_EN);
		int_in = cp9_read(p, RAW_IN + INT_EN);
		ostd = cp9_read(p, PORT_OSTD);
		int_ostd = cp9_read(p, PORT_INT_OSTD);
		idle = cp9_first_mismatch(frame_checks, frames, ARRAY_SIZE(frames)) ==
		       ARRAY_SIZE(frames) && !int_out && !int_in && !ostd && !int_ostd;
		if (imgo) {
			p->imgo_ostd_busy |= !!(ostd | int_ostd);
			idle &= !fault && (port & PORT_MASK) == BIT(0) &&
				(frames[4] & TG_IDLE_MASK) == TG_IDLE &&
				(frames[5] & TG_IDLE_MASK) == TG_IDLE;
		}
		quiet = idle ? quiet + 1 : 0;
		pr_info("teardown_drain check=%s sample=%u port=%08x cmos=%08x/%08x vf=%08x/%08x tg=%08x/%08x mod5=%08x/%08x int=%08x/%08x ostd=%08x/%08x status=%s quiet=%u fault=%d\n",
			check, polls + 1, port, frames[0], frames[1], frames[2], frames[3],
			frames[4], frames[5], frames[6], frames[7], int_out, int_in,
			ostd, int_ostd, idle ? "pass" : "busy", quiet, fault);
		if (imgo && polls >= 2 &&
		    (fault || (p->imgo_errors && p->imgo_ostd_busy)))
			return cp9_teardown_status(p, check, -EIO);
		if (quiet == 3)
			return cp9_teardown_status(p, check, 0);
		p->ops->pause(p);
	}
	return cp9_teardown_status(p, check, -ETIMEDOUT);
}

static int cp10_measure(struct cp9 *p)
{
	static const u32 fifo[] = { 0x10000040, 0x10400040, 0x10400040,
				    0x00400040, 0x00400040 };
	bool fifo_ready = true, fbc_off = true, modules_off = true;
	bool format_agrees = true;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(imgo_cold_regs); i++) {
		u16 off = imgo_cold_regs[i].off;
		u32 outer, inner;

		if (p->ops->faulted(p) || !cp9_port_translated(p))
			return cp9_teardown_status(p, "phase-a-translation", -EIO);
		outer = cp9_read(p, RAW_OUT + off);
		inner = cp9_read(p, RAW_IN + off);
		pr_info("phase_a reg=%s offset=0x%04x outer=0x%08x inner=0x%08x\n",
			imgo_cold_regs[i].name, off, outer, inner);
		if (off >= IMGO_CON0 && off <= IMGO_CON4)
			fifo_ready &= outer == fifo[(off - IMGO_CON0) / 4] && outer == inner;
		if (off == FMT_SEL || off == FMT2_SEL || off == 0x0080)
			format_agrees &= outer == inner && outer != U32_MAX;
		if (off <= 0x0014)
			modules_off &= !(outer | inner);
		if (off == IMGO_FBC_CTL1)
			fbc_off &= !((outer | inner) & IMGO_FBC_MODE);
		if (off == IMGO_WFBC_EN)
			fbc_off &= !((outer | inner) & BIT(0));
	}
	/* The probe owns RAW A. Log every error-status read, including clear-on-read. */
	p->imgo_diagnostics = true;
	cp10_debug_snapshot(p, "phase-a");
	cp10_error_status(p, "phase-a");
	pr_info("phase_a skipped=0x3d04,0x03b4 reason=read-semantics-unqualified\n");
	pr_info("phase_b_gate fifo_ready=%u fbc_off=%u modules_off=%u format_agrees=%u error_status=0x%08x\n",
		fifo_ready, fbc_off, modules_off, format_agrees, p->imgo_errors);
	return fifo_ready && fbc_off && modules_off && format_agrees &&
	       !p->imgo_errors ? 0 : -EBUSY;
}

static int cp10_readback(struct cp9 *p, const struct cp9_reg *reg, u32 expected)
{
	u32 outer = cp9_read(p, RAW_OUT + reg->off);
	u32 inner = cp9_read(p, RAW_IN + reg->off);

	pr_info("imgo_readback offset=0x%04x outer=0x%08x inner=0x%08x expected=0x%08x\n",
		reg->off, outer, inner, expected);
	return outer == expected && inner == expected ? 0 : -EIO;
}

static int cp10_frames(struct cp9 *p, u32 baseline)
{
	ktime_t begin = p->ops->now(p), next = begin;
	ktime_t cutoff = ktime_add_ms(begin, IMGO_FRAME_MS);
	unsigned int poll;

	for (poll = 1; poll <= IMGO_FRAME_MS; poll++) {
		struct cp9_frame_sample sample;
		ktime_t now = p->ops->now(p);
		u32 ostd, int_ostd, port;
		int fault;
		u8 frames, total;
		bool complete;

		sample.sof = cp9_read(p, RAW_OUT + SOF_COUNT);
		sample.size = cp9_read(p, RAW_OUT + FRAME_SIZE);
		sample.state = cp9_read(p, RAW_OUT + TG_STATE);
		sample.vf = cp9_read(p, RAW_IN + VF_CON);
		ostd = cp9_read(p, PORT_OSTD);
		int_ostd = cp9_read(p, PORT_INT_OSTD);
		port = cp9_read(p, PORT_CON);
		fault = p->ops->faulted(p);
		frames = (u8)((sample.state >> 16) - (baseline >> 16));
		total = (u8)((sample.state >> 24) - (baseline >> 24));
		p->frames = min(frames, total);
		p->frame_size = sample.size;
		p->tg_state = sample.state;
		complete = p->frames >= 2;
		pr_info("imgo_sample index=%u ms=%lld sof=0x%08x size=0x%08x tg=0x%08x frames=%u/%u vf=0x%08x ostd=0x%08x/0x%08x port=0x%08x fault=%d\n",
			poll, ktime_ms_delta(now, begin), sample.sof, sample.size,
			sample.state, frames, total, sample.vf, ostd, int_ostd, port, fault);
		cp10_error_status(p, "counter");
		if (fault || !cp9_port_translated(p) ||
		    cp9_read(p, RAW_OUT + MOD5_EN) != IMGO_ENABLE ||
		    cp9_read(p, RAW_IN + MOD5_EN) != IMGO_ENABLE)
			return -EIO;
		if (p->imgo_errors)
			return 0;
		if (complete || !ktime_before(now, next)) {
			p->ops->report_hops(p, ktime_ms_delta(now, begin), complete, &sample);
			next = ktime_add_ms(now, 40);
		}
		if (!ktime_before(now, cutoff))
			break;
		if (complete) {
			if (!(sample.vf & TG_ENABLE) ||
			    (sample.size != PIXEL_FRAME_SIZE && sample.size != PIXEL_FRAME_SIZE + 1))
				return -ERANGE;
			return 0;
		}
		p->ops->pause(p);
	}
	return -ETIMEDOUT;
}

static int cp10_frame(struct cp9 *p)
{
	static const struct cp9_reg enable = { MOD5_EN, IMGO_ENABLE, IMGO_ENABLE };
	struct cp9_saved saved;
	u32 original[ARRAY_SIZE(imgo_program)];
	u32 baseline;
	unsigned int i;
	int ret, clean = 0;
	bool sensor = false;

	p->step = "IMGO setup";
	ret = cp9_save(p, &saved);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(imgo_program); i++) {
		const struct cp9_reg *reg = &imgo_program[i];

		original[i] = cp9_read(p, RAW_OUT + reg->off);
		if (original[i] != cp9_read(p, RAW_IN + reg->off))
			return -EBUSY;
	}
	ret = p->ops->route(p, true);
	if (ret)
		goto finish;
	sensor = true;
	ret = p->ops->sensor(p, true);
	for (i = 0; !ret && i < ARRAY_SIZE(imgo_program); i++) {
		const struct cp9_reg *reg = &imgo_program[i];

		if (reg->off == MOD_EN) {
			ret = cp9_write(p, RAW_OUT + MOD_EN, TG_ENABLE, TG_ENABLE);
			if (!ret)
				ret = cp9_write(p, RAW_OUT + MOD_EN, SEP_ENABLE, SEP_ENABLE);
			continue;
		}
		ret = cp9_write(p, RAW_OUT + reg->off, reg->mask, reg->pattern);
	}
	if (!ret)
		ret = cp9_latch_load(p);
	for (i = 0; !ret && i < ARRAY_SIZE(imgo_program); i++) {
		const struct cp9_reg *reg = &imgo_program[i];

		ret = cp10_readback(p, reg, (original[i] & ~reg->mask) | reg->pattern);
	}
	if (ret)
		goto finish;

	p->step = "IMGO frame";
	/* A failed enable or latch may have reached the writer. Always stop it. */
	p->imgo_started = true;
	ret = cp9_write(p, RAW_OUT + MOD5_EN, IMGO_ENABLE, IMGO_ENABLE);
	if (!ret)
		ret = cp9_latch_load(p);
	if (!ret)
		ret = cp10_readback(p, &enable, IMGO_ENABLE);
	for (i = 0; !ret && i < ARRAY_SIZE(imgo_program); i++) {
		const struct cp9_reg *reg = &imgo_program[i];

		if (reg->off == MOD_EN || reg->off == FMT_SEL || reg->off == FMT2_SEL)
			ret = cp10_readback(p, reg, (original[i] & ~reg->mask) | reg->pattern);
	}
	if (!ret)
		ret = cp9_write(p, RAW_OUT + SEN_MODE, TG_ENABLE, TG_ENABLE);
	if (!ret)
		ret = cp9_toggle_tg_db(p);
	baseline = cp9_read(p, RAW_OUT + TG_STATE);
	pr_info("imgo_baseline tg=0x%08x\n", baseline);
	cp10_error_status(p, "before-vf");
	if (!ret && !p->imgo_errors) {
		ret = cp9_write(p, RAW_OUT + VF_CON, TG_ENABLE, TG_ENABLE);
		if (!ret && !(cp9_read(p, RAW_OUT + VF_CON) & TG_ENABLE))
			ret = -EIO;
		if (!ret)
			ret = cp10_frames(p, baseline);
	}
	p->imgo_stopping = true;
	clean = cp9_stop_tg(p);
	/* Try every shutdown stage even when a prior stage or DMA failed. */
	if (cp9_teardown_write(p, "imgo-off", RAW_OUT + MOD5_EN, IMGO_ENABLE, 0))
		clean = clean ?: -EIO;
	if (cp9_teardown_status(p, "imgo-off-latch", cp9_latch_load(p)))
		clean = clean ?: -EIO;
	if (cp9_teardown_status(p, "imgo-off-readback", cp10_readback(p, &enable, 0)))
		clean = clean ?: -EIO;
	cp10_error_status(p, "after-frame");
	cp10_debug_snapshot(p, "post-stop");
finish:
	if (sensor && cp9_teardown_status(p, "sensor-off", p->ops->sensor(p, false)))
		clean = clean ?: -EIO;
	if (cp9_teardown_status(p, "receiver-restore", p->ops->route(p, false)))
		clean = clean ?: -EIO;
	if (cp9_wait_idle(p, "imgo-drain"))
		clean = clean ?: -EIO;
	p->imgo_stopping = false;
	/* A late DMA error can still be recorded after a failed frame check. */
	p->imgo_frame = p->imgo_started && !clean &&
		(!ret || (p->imgo_errors && (ret == -ETIMEDOUT || ret == -ERANGE)));
	p->imgo_started = false;
	if (p->imgo_frame && !ret && (!p->imgo_errors || cp10_error_may_release(p))) {
		for (i = 0; i < ARRAY_SIZE(imgo_program); i++) {
			const struct cp9_reg *reg = &imgo_program[i];
			int restore;

			restore = cp9_write(p, RAW_OUT + reg->off, reg->mask, original[i] & reg->mask);
			clean = clean ?: restore;
		}
		ret = cp9_restore(p, &saved, 0, "imgo-restore");
		for (i = 0; i < ARRAY_SIZE(imgo_program); i++) {
			int verify = cp10_readback(p, &imgo_program[i], original[i]);

			clean = clean ?: verify;
		}
	}
	p->pinned = clean || (ret && !p->imgo_frame);
	return ret ?: clean;
}

static int cp10_finish_image(struct cp9 *p)
{
	int ret;

	cp10_error_status(p, "before-buffer");
	if (p->ops->faulted(p) || (p->imgo_errors && p->imgo_ostd_busy))
		return -EIO;
	ret = cp9_teardown_status(p, "sentinels-and-guards", p->ops->verify_guards(p));
	if (ret)
		return ret;
	cp10_error_status(p, "before-unmap");
	if (p->ops->faulted(p) || (p->imgo_errors && p->imgo_ostd_busy))
		return -EIO;
	if (!p->imgo_errors)
		return p->imgo_changed_rows ? 0 : -EUCLEAN;

	ret = cp9_teardown_status(p, "imgo-private-save", p->ops->save_error_image(p));
	if (ret)
		return ret;
	cp10_error_status(p, "after-private-save");
	return !p->ops->faulted(p) && cp10_error_may_release(p) ? 0 : -EIO;
}

static int cp9_run(struct cp9 *p)
{
	int ret, clean;

	p->step = "exclusion and resources";
	ret = p->ops->claim(p);
	if (ret)
		goto drop;
	p->step = "PD14 hold";
	ret = p->ops->power_raw(p);
	if (ret)
		goto drop;
	p->step = "RAW A clocks";
	ret = p->ops->clock_raw(p);
	if (ret)
		goto drop;
	p->step = "LARB16 clocks";
	ret = p->ops->clock_larb(p);
	if (ret)
		goto drop;
	p->step = "CSI receiver power and clocks";
	ret = p->ops->hold_receiver(p);
	if (ret)
		goto drop;
	p->step = "cold preconditions";
	ret = cp9_cold(p);
	if (ret)
		goto drop;
	p->step = "sentinels";
	ret = p->ops->fill(p);
	if (ret)
		goto drop;
	p->step = "map";
	ret = p->ops->map(p);
	if (ret == -EUCLEAN)
		goto pin;
	if (ret)
		goto drop;
	p->step = "read-only arm";
	ret = p->ops->arm(p, cp9_arm_read_only);
	if (ret)
		goto pin;
	p->step = "translation gate";
	p->gate_word = cp9_read(p, PORT_CON);
	if ((p->gate_word & PORT_MASK) != BIT(0) || p->iova != SLOT_IOVA ||
	    p->ops->faulted(p)) {
		ret = -EIO;
		goto pin;
	}
	p->translated = true;
	if (p->imgo_trial) {
		p->step = "Phase A";
		ret = cp10_measure(p);
		if (!ret)
			ret = cp10_frame(p);
	} else {
		p->step = "latch";
		ret = cp9_latch(p);
		if (!ret) {
			p->step = "pixel count";
			ret = cp9_pixel(p);
		}
	}
	if (p->pinned) {
		cp10_terminal_status(p);
		goto pin;
	}
	if (!ret)
		p->step = "drain and guards";
	clean = cp9_wait_idle(p, "final-drain");
	if (!clean && p->imgo_frame)
		clean = cp9_teardown_status(p, "imgo-buffer-disposition", cp10_finish_image(p));
	else if (!clean)
		clean = cp9_teardown_status(p, "sentinels-and-guards", p->ops->verify_guards(p));
	cp10_terminal_status(p);
	if (clean || (p->imgo_frame && ret)) {
		ret = ret ?: clean;
		goto pin;
	}
	if (!ret)
		p->step = "unmap";
	clean = cp9_teardown_status(p, "unmap", p->ops->unmap(p));
	if (clean) {
		ret = ret ?: clean;
		goto pin;
	}
	p->translated = false;
drop:
	if (!ret)
		p->step = "release and verify off";
	clean = cp9_teardown_status(p, "release", p->ops->drop(p));
	return ret ?: clean;
pin:
	p->pinned = true;
	if (!p->teardown_first)
		p->teardown_first = p->step;
	pr_err("teardown_pinned first=%s result=%d\n", p->teardown_first, ret);
	return ret;
}

#endif
