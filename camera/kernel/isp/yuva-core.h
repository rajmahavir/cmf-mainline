/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_YUVA_CORE_H
#define CMF_YUVA_CORE_H

#include <linux/bits.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/printk.h>
#include <linux/types.h>

#include "yuva-dma.h"
#include "cmf-gc16b3c-warm.h"

enum cp12_bank { RAW_OUTER, RAW_INNER, RMS_OUTER, RMS_INNER, YUV_OUTER, YUV_INNER, LARB17, CAMSYS_MAIN, LARB16 };
#include "am16-manifest.h"
#include "am27-init.h"
#include "am31-manifest.h"
#include "am32-o1.h"
#include "am33-stats.h"

enum cp12_stage { PD13, PD14, SUB_COMMON1, LARB17_CLOCKS, ENGINE_CLOCKS, RECEIVER };

#define CP12_YUV_IDLE 0x01efffff
#define CP12_YUV_WRITERS 0x600
#define AM54_FMT5_SEL 0x0080
#define AM54_IMGO_FMT_MASK GENMASK(7, 0)
#define AM42_SEL2 0x0068
#define AM42_IMGO_SHIFT 10
#define AM42_IMGO_MASK GENMASK(11, 10)
/* Am48: MOD3_EN (0x08) is the processing-enable bank; NDG_R1 is its top field. */
#define AM48_MOD3_OFF 0x08
#define AM48_MOD3_MASK GENMASK(26, 0)
/* Am49: RAWI_R5 memory-input channel, LARB16 port 4 (vendor M2M path). */
#define AM49_MOD6		0x14
#define AM49_RAWI_TRIG		0x00c0
#define AM49_RAWI_R5_TRIG	BIT(3)
#define AM49_RAWI_R5_EN		BIT(6)
#define AM49_RAWI_R5_BASE	0x4480
#define AM49_RAWI_SAVE		7	/* +0x00 base .. +0x18 stride, as IMGO_R1 */
#define AM49_RAWI_ERR		(AM49_RAWI_R5_BASE + 0x34)
#define AM49_RAWI_LINE_CNT	0x40b8	/* DC_DBG_LINE_CNT_RAWI_R5: {W,H}<<16 | {R,L} */
#define AM49_SRC_OFF		0x3e0000U
#define AM49_SRC_ROW		2900U
#define AM49_SRC_STRIDE		2912U
#define AM49_SRC_ROWS		32U
#define CP12_FBC_SEL 0x00a0
#define CP12_FBC_RCNT_INC 0x00a4
#define CP12_WFBC_EN 0x03b0
#define CP12_WFBC_INC 0x03b4
#define CP12_FBC_Y_CTL1 0x3c00
#define CP12_FBC_UV_CTL1 0x3c08
#define CP12_FBC_ENABLE BIT(15)
#define CP12_FBC_VALID GENMASK(23, 16)
#define CP12_TG_FRAME_SIZE 0x01200511 /* Am5: TG counts 1296 + 1 lines (CP9) */
#define CP12_SRC_WIDTH 2304U
#define CP12_SRC_HEIGHT 1296U
#define CP12_WINDOW(n) (((n) - 1) << 16)
#define CP12_DIM(w, h) (((h) << 16) | (w))
#define CP12_TG_GRAB_X(width) (((width) / 8) << 16)
/* Am34 T: with DBL_DATA_BUS=3 the TG counts pixels; stock grabs PXL_E=2320 (pixels). */
#define CP12_TG_GRAB(p, width) ((p)->stock_input ? (width) << 16 : CP12_TG_GRAB_X(width))
#define CP12_TG_MODE(p) ((p)->stock_input ? 0x06010031U : 0x06000031U)
#define AM34_TG_ERR_CTL 0x072c
#define AM34_TG_TS_CTL 0x0770
#define AM34_TG_FRM_CNT 0x0734
#define AM18_PCSR_SIZE CP12_DIM(GC16B3C_PREVIEW_WIDTH, GC16B3C_PREVIEW_HEIGHT)
#define CP12_TG_STATE 0x073c
#define CP12_TG_IDLE_MASK GENMASK(13, 8)
#define CP12_TG_IDLE BIT(8)
#define CP12_TG_CMOS 0x0700
#define CP12_TG_VF 0x0704
#define CP12_TG_DB 0x0710
#define CP12_RAW_INT 0x0104
#define CP12_YUV_INT 0x0104
#define CP12_YUV_DONE BIT(1)
#define CP12_YUV_DMA_ERROR BIT(2)
#define CP12_RAW_ERRORS (BIT(6) | BIT(7) | BIT(25))
#define CP12_PORT_MASK (GENMASK(15, 8) | BIT(0))
#define CP12_OSTD 0x280
#define CP12_INT_OSTD 0x780
#define CP12_PORT 0x380

/* Am45 Q2L: LARB control, followed by port 0 and port 5 registers. */
static const u16 cp12_larb_capture_offsets[] = {
	0x000, 0x00c, 0x020, 0x024, 0x040, 0x070, 0x078, 0x07c,
	0x200, 0x214, 0x280, 0x294, 0x380, 0x394, 0x780, 0x794,
};
#define CP12_DM_WORDS 40
#define AM29_RAW_SOF BIT(8)
#define AM29_SOF_LIMIT 4

/* Am20: buffered observations; no per-sample printk in the VF loop. */
struct am21_sample {
 u32 ccu[9], main[2][6], mainx[2][6], dcm[3][8], reqrdy[3][16];
};
#include "am21-fields.h"
struct am20_bin { u64 count, first_ns, last_ns; };
struct am20_frame {
    u64 ns;
    u32 frames, size, obc[8], writer[4], int2;
 struct am21_sample status;
};
struct cp12;
struct am23_blob;
struct cp12_ops {
 int (*bank_snapshot)(struct cp12 *p);
	int (*claim)(struct cp12 *p);
	int (*enable)(struct cp12 *p, enum cp12_stage stage);
	int (*drop)(struct cp12 *p);
	u32 (*read)(struct cp12 *p, enum cp12_bank bank, u16 off);
	int (*write)(struct cp12 *p, enum cp12_bank bank, u16 off, u32 word);
	int (*fill)(struct cp12 *p);
 int (*cq_publish)(struct cp12 *p, const struct am23_blob *blob);
 int (*cq_integrity)(struct cp12 *p, const struct am23_blob *blob);
 int (*sof_start)(struct cp12 *p);
 int (*sof_stop)(struct cp12 *p);
 int (*sof_result)(struct cp12 *p);
 u32 (*cq_irq_status)(struct cp12 *p);
 u32 (*raw_irq_status)(struct cp12 *p);
	int (*map)(struct cp12 *p);
	int (*arm)(struct cp12 *p, int (*admit)(void *));
	int (*unmap)(struct cp12 *p);
	bool (*faulted)(struct cp12 *p);
	int (*route)(struct cp12 *p, bool on);
	int (*sensor)(struct cp12 *p, bool on);
	int (*inspect)(struct cp12 *p, bool may_have_frame);
	void (*pause)(struct cp12 *p);
 void (*reset_delay)(struct cp12 *p);
	void (*tight_pause)(struct cp12 *p);
	ktime_t (*now)(struct cp12 *p);
	void (*log_pcsr)(struct cp12 *p, const char *phase);
};

/* Microseconds from the VF write; the first reading is a pre-VF baseline. */
static const unsigned int am43_targets_us[] = {
 0, 200, 1000, 4000, 8000, 16000, 32000, 64000, 125000, 250000, 500000, 975000,
};

static const u32 am47_selectors[] = {
	0x17, 0x117, 0x217, 0x317, 0x817, 0x10717, 0x30717, 0x87,
	0xaa, 0xab, 0x12c0, 0x12c1,
};
struct am47_sample {
	s64 us, end_us;
	bool valid, blocked_before, blocked_after;
	u32 inner_echo, outer[ARRAY_SIZE(am47_selectors)], inner[ARRAY_SIZE(am47_selectors)];
};

struct am43_sample {
 s64 us;
 u32 tg_state, tg_error_count, frame_size, req1, rdy1, req6, rdy6;
};

/* Am52 Q2T dense trace sample. */
struct am52_sample {
 s64 us;
 u32 req[8], rdy[8], tg_state, err_cnt, frame_size, pos_outer, pos_inner;
};
#define AM52_SAMPLES 512
struct cp12;
static inline unsigned int cp12_imgo_row(const struct cp12 *p);
static inline unsigned int cp12_imgo_stride(const struct cp12 *p);
static inline unsigned int cp12_imgo_rows(const struct cp12 *p);

struct cp12 {
	const struct cp12_ops *ops;
	const char *phase;
	const u32 *dm, *replay;
	u32 replay_saved[ARRAY_SIZE(am16_destinations)];
	bool replay_snapshot, replay_partial;
	bool replay_unreadable[ARRAY_SIZE(am16_destinations)];
	dma_addr_t iova;
	u32 baseline[2], errors[2], raw_status, yuv_status, frame_size, tg_before;
	unsigned int frames;
	unsigned int y_rows, uv_rows;
	bool ostd_seen, mid_sampled; /* Am5 */
	u32 halt_saved[5], ll_saved[4], cq_saved; /* Am13 */
	u32 priority_saved;
	bool priority_variant, priority_saved_valid;
	bool startup_saved;
	bool raw_ready, power_verified, guard_passed, filled, armed;
	bool stock_geometry;
 bool stock_input; /* Am34 T: stock 2320x1744 input + stock TG words, S image */
 bool lsci, lsci_saved_valid, lsci_attempted;
 bool ltm; const u32 *cq_table; /* Am36 W: LTM on, RAW 0x6000 table via CQ bursts */
 unsigned int imgo_sel;
 u32 mod3_disable; /* Am48: MOD3 enable bits cleared after the stock image is applied */
 bool q2_trace;
 bool larb_capture;
 bool imgo_debug, dbg_mux_dirty;
 u32 dbg_saved;
 struct am47_sample dbg_samples[4];
 bool imgo_wfbc, imgo_wfbc_touched;
 /* Am49: RAWI_R5 memory-input first contact. */
 bool rawi, rawi_touched;
 u32 rawi_saved[AM49_RAWI_SAVE], rawi_mod6_saved, rawi_trig_saved;
 ktime_t q2_start;
 unsigned int q2_samples;
 struct am43_sample q2_trace_data[ARRAY_SIZE(am43_targets_us)];
 bool am52, am52_started, am52_done, am52_mux_set; /* Am52 Q2T */
 bool am54, am54_fmt_touched, imgo_wide, imgo_narrow, imgo_full; /* Am55 16-bit / Am56 296-px / Am57 full-frame IMGO */
 unsigned int yuv_credit, am58_credits, am58_last_frames; int am58_result; /* Am58: YUV WFBC credits (1 pre-VF, 2 also per frame) */
 unsigned int imgo_fmt;
 u32 am54_fmt_saved;
 unsigned int am52_n, am52_reads; s64 am52_blocked_us;
 struct am52_sample am52_trace[AM52_SAMPLES];
 bool imgo, imgo_saved_valid, imgo_attempted; u32 imgo_saved[AM41_IMGO_SAVE + 1]; /* Am41 Q */
 bool am40z, z_saved_valid; const u32 *z_words; u32 z_saved[5]; unsigned int z_attempted; /* Am40 Z */ u32 lsci_saved[AM35_LSCI_WORDS]; /* Am35 V */
 u32 tg_err_original, tg_ts_original;
	bool fbc_probe;
	bool tg_probe, late_toggle, selector_saved;
 bool full_image,snapshot_requested;
 const u32 *image_words;
 u32 image_saved[ARRAY_SIZE(am31_dest)];
 unsigned int image_attempted;
 bool image_saved_valid,image_applied;
 bool stats,stats_saved_valid;
 dma_addr_t stats_iova;
 const u32 *stats_words;
 u32 stats_saved[AM33_STATS_DMAS][AM33_SAVE_WORDS];
 unsigned int stats_attempted;
 bool stock_reset,reset_window,reset_saved_valid,reset_uncertain;
 const u32 *init_words;
 u32 init_saved[ARRAY_SIZE(am27_init)],reset_saved[8];
 bool cq_path, cq_mapped, cq_regs_saved, cq_inflight, cq_done;
 dma_addr_t cq_iova;
 size_t cq_bytes;
 const u32 *cq_words;
 struct am23_blob *cq_blob;
 u32 cq_registers[11], cq_status;
 bool per_frame_cq, sof_active;
 unsigned int sof_reapplies;
 u32 cq_frame_words[ARRAY_SIZE(am16_destinations)];
 unsigned int cq_conflicts;
 bool tg_bus8, tg_mode_saved;
 u32 tg_mode_original;
 bool am21, dcm_off, vendor_init, am21_saved, status_stop;
 u32 am21_saved_words[22], vendor_done, pending_int[2];
	u32 selector;
	struct am20_bin tg_hist[2][4];
	struct am20_frame tg_frame[8];
	unsigned int tg_records;
	u32 tg_last_frames;
	u64 tg_samples;
	bool programmed, route_attempted, sensor_attempted, cmos_attempted, vf_attempted;
	bool pinned;
};

struct cp12_reg { u16 off; u32 value; };

/* am22 f01, MAIN#71/#72 and MAIN#68/#69. +0x1c and +0x38 are inferred names. */
static const struct cp12_dma_words cp12_stock_dma[2] = {
	{ .unnamed = 0, .con = { 0x10000207, 0x10670033, 0x10cf009b, 0x81370103, 0x80330000 },
	  .tail_offset = 0x38, .tail_value = 0 },
	{ .unnamed = 0, .con = { 0x100001b9, 0x1058002c, 0x10b00084, 0x810800dc, 0x802c0000 },
	  .tail_offset = 0x38, .tail_value = 0 },
};

static inline u32 cp12_read(struct cp12 *p, enum cp12_bank bank, u16 off)
{
	return p->ops->read(p, bank, off);
}

static inline bool cp12_healthy(struct cp12 *p)
{
	return !p->ops->faulted(p) &&
	       (cp12_read(p, LARB17, CP12_PORT) & CP12_PORT_MASK) == BIT(0);
}

static inline bool cp12_no_ostd(struct cp12 *p)
{
	return !(cp12_read(p, LARB17, CP12_OSTD) | cp12_read(p, LARB17, CP12_INT_OSTD));
}

/* Am13: stock AP start-up words (GPL initialize()/init_camsys_settings(), SRT branch). */
static const u16 cp12_halt_off[5] = { 0x0c4, 0x0c8, 0x0cc, 0x0d0, 0x0f4 };
static const u32 cp12_halt_val[5] = { 0x6, 0x6, 0xc0a, 0xc0a, 0xf0 };
static const struct { enum cp12_bank bank; u16 off; } cp12_ll[4] = {
	{ RAW_OUTER, 0x4090 }, { YUV_OUTER, 0x4090 }, { YUV_OUTER, 0x4098 }, { YUV_OUTER, 0x40a0 },
};

static inline bool cp12_halt_ok(u16 off)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(cp12_halt_off); i++)
		if (off == cp12_halt_off[i])
			return true;
	return false;
}

static inline int cp12_write(struct cp12 *p, enum cp12_bank bank, u16 off, u32 word)
{
	if (!p->armed || !p->guard_passed || bank == RAW_INNER || bank == RMS_INNER ||
	    bank == YUV_INNER || bank == LARB17 ||
	    (bank == CAMSYS_MAIN && !cp12_halt_ok(off) && !(p->priority_variant && off == 0x328)) ||
	    (bank == YUV_OUTER && (off == CP12_Y_BASE + CP12_DMA_ERR ||
				  off == CP12_UV_BASE + CP12_DMA_ERR ||
				  (off >= CP12_FBC_Y_CTL1 && off <= CP12_FBC_UV_CTL1 + 4))))
		return -EPERM;
	return p->ops->write(p, bank, off, word);
}

static inline int cp12_program(struct cp12 *p, enum cp12_bank bank,
			      const struct cp12_reg *regs, unsigned int count)
{
	unsigned int i;
	int ret;

	for (i = 0; i < count; i++) {
		ret = cp12_write(p, bank, regs[i].off, regs[i].value);
		if (ret)
			return ret;
	}
	return 0;
}

static inline int cp12_modify(struct cp12 *p, enum cp12_bank bank, u16 off, u32 mask, u32 word)
{
	return cp12_write(p, bank, off, (cp12_read(p, bank, off) & ~mask) | word);
}

static inline int cp12_dma_write_reg(void *context, unsigned int off, u32 value)
{
	return cp12_write(context, YUV_OUTER, off, value);
}

static inline int cp12_latch(struct cp12 *p)
{
	int ret;

	ret = cp12_modify(p, RAW_OUTER, 0x60, BIT(4), 0);
	if (ret)
		return ret;
	ret = cp12_modify(p, RAW_OUTER, 0x60, BIT(4), BIT(4));
	if (ret)
		return ret;
	return cp12_modify(p, RAW_OUTER, 0x60, BIT(5), BIT(5));
}

static inline void am16_save(struct cp12 *p)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(am16_destinations); i++)
		p->replay_saved[i] = cp12_read(p, am16_destinations[i].bank,
					      am16_destinations[i].offset);
	p->replay_snapshot = true;
}

static inline int am16_apply(struct cp12 *p)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(am16_destinations); i++) {
		int ret = cp12_write(p, am16_destinations[i].bank,
				     am16_destinations[i].offset, p->replay[i]);

		if (ret)
			return ret;
	}
	return 0;
}

static inline int am16_verify(struct cp12 *p, const u32 *expected, bool before_arm)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(am16_destinations); i++) {
		enum cp12_bank bank = am16_destinations[i].bank;
		u16 offset = am16_destinations[i].offset;

		u32 actual;

		if (p->replay_partial && p->replay_unreadable[i])
			continue;
		actual = cp12_read(p, bank, offset);
		if (actual == expected[i])
			continue;
		if (before_arm) {
			p->replay_unreadable[i] = true;
			pr_err("am16 unreadable bank=%u offset=%04x written=%08x read=%08x\n",
			       bank, offset, expected[i], actual);
		} else {
			pr_err_ratelimited("am16 replay readback mismatch bank=%u offset=%04x\n",
					   bank, offset);
		}
		ret = -EIO;
	}
	return ret;
}

static inline int am16_restore(struct cp12 *p)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(am16_destinations); i++) {
		enum cp12_bank bank = am16_destinations[i].bank;
		u16 offset = am16_destinations[i].offset;

		bool unreadable = p->replay_partial && p->replay_unreadable[i];
		int step;

		/* A fixed read can equal the snapshot even after the overlay changed. */
		if (!unreadable && cp12_read(p, bank, offset) == p->replay_saved[i])
			continue;
		step = cp12_write(p, bank, offset, p->replay_saved[i]);
		if (step && unreadable)
			pr_err("am16 unreadable restore write bank=%u offset=%04x result=%d\n",
			       bank, offset, step);
		else
			ret = ret ?: step;
	}
	ret = cp12_latch(p) ?: ret;
	return am16_verify(p, p->replay_saved, false) ?: ret;
}

static inline int cp12_tg_latch(struct cp12 *p)
{
	int ret = cp12_modify(p, RAW_OUTER, CP12_TG_DB, BIT(8), BIT(8));

	return ret ?: cp12_modify(p, RAW_OUTER, CP12_TG_DB, BIT(8), 0);
}

static inline bool cp12_tg_off(struct cp12 *p)
{
	return !((cp12_read(p, RAW_OUTER, CP12_TG_CMOS) | cp12_read(p, RAW_INNER, CP12_TG_CMOS) |
		  cp12_read(p, RAW_OUTER, CP12_TG_VF) | cp12_read(p, RAW_INNER, CP12_TG_VF)) & BIT(0));
}

/* CP12 Am6: GPL set_topdebug_rdyreq(ALL_THE_TIME) and dump_topdebug_rdyreq(). */
#define CP12_DBG_SET 0x3f0
#define CP12_DBG_PORT 0x3f4
#define CP12_DBG_SET2 0x3f8

static inline int cp12_topdebug_arm(struct cp12 *p)
{
	static const enum cp12_bank banks[] = { RAW_OUTER, YUV_OUTER, RMS_OUTER };
	unsigned int i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(banks) && !ret; i++) {
		ret = cp12_write(p, banks[i], CP12_DBG_SET, (1U << 16) | (0xaU << 12));
		ret = ret ?: cp12_write(p, banks[i], CP12_DBG_SET2, 1);
	}
	return ret;
}

static inline void cp12_topdebug_dump(struct cp12 *p, const char *tag)
{
	static const u8 full[] = { 0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6,
				   0x8, 0x9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf };
	static const u8 rms[] = { 0x0, 0x1, 0x2, 0x8, 0x9, 0xa, 0xf };
	static const struct { enum cp12_bank bank; const char *name; const u8 *sel; unsigned int n; } b[] = {
		{ RAW_OUTER, "RAW", full, sizeof(full) }, { YUV_OUTER, "YUV", full, sizeof(full) },
		{ RMS_OUTER, "RMS", rms, sizeof(rms) },
	};
	unsigned int i, j;

	for (i = 0; i < ARRAY_SIZE(b); i++) {
		u32 set = (cp12_read(p, b[i].bank, CP12_DBG_SET) & 0xfff000) | 1;

		for (j = 0; j < b[i].n; j++) {
			if (cp12_write(p, b[i].bank, CP12_DBG_SET, set | (u32)b[i].sel[j] << 8))
				return;
			pr_info("cp12 topdebug %s %s sel=%x set=%08x port=%08x\n", tag, b[i].name,
				b[i].sel[j], cp12_read(p, b[i].bank, CP12_DBG_SET),
				cp12_read(p, b[i].bank, CP12_DBG_PORT));
		}
	}
}

static inline bool cp12_fbc_empty(u32 ctl1)
{
	return (ctl1 & (CP12_FBC_ENABLE | CP12_FBC_VALID)) == CP12_FBC_ENABLE;
}

static inline bool cp12_fbc_sample(struct cp12 *p, const char *tag)
{
	static const struct { enum cp12_bank bank; const char *name; } views[] = {
		{ YUV_OUTER, "outer" }, { YUV_INNER, "inner" },
	};
	bool empty = false;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(views); i++) {
		enum cp12_bank bank = views[i].bank;
		u32 y_ctl1 = cp12_read(p, bank, CP12_FBC_Y_CTL1);
		u32 y_ctl2 = cp12_read(p, bank, CP12_FBC_Y_CTL1 + 4);
		u32 uv_ctl1 = cp12_read(p, bank, CP12_FBC_UV_CTL1);
		u32 uv_ctl2 = cp12_read(p, bank, CP12_FBC_UV_CTL1 + 4);
		u32 sel = cp12_read(p, bank, CP12_FBC_SEL);
		u32 rcnt = cp12_read(p, bank, CP12_FBC_RCNT_INC);
		u32 wfbc = cp12_read(p, bank, CP12_WFBC_EN);
		u32 wcnt = cp12_read(p, bank, CP12_WFBC_INC);

		if (!p->tg_probe || strcmp(tag, "mid"))
			pr_info("cp12 fbc %s %s y=%08x/%08x uv=%08x/%08x sel=%08x rcnt_inc=%08x wfbc_en=%08x wfbc_inc=%08x\n",
			tag, views[i].name, y_ctl1, y_ctl2, uv_ctl1, uv_ctl2, sel, rcnt, wfbc, wcnt);
		/* The latched inner controls describe the active writers. */
		if (bank == YUV_INNER)
			empty = cp12_fbc_empty(y_ctl1) || cp12_fbc_empty(uv_ctl1);
	}
	return empty;
}

/* CP12 Am7/Am12: read-only dump of CAMCTL, RAW INT/CAMCQ, DMA-top, and CAMSYS_MAIN. */
static inline void cp12_regs_dump_range(struct cp12 *p, enum cp12_bank bank, const char *name,
					u16 start, u16 end)
{
	u16 off;

	for (off = start; off < end; off += 0x20)
		pr_info("cp12 regs %s %s %04x: %08x %08x %08x %08x %08x %08x %08x %08x\n",
			"mid", name, off,
			cp12_read(p, bank, off), cp12_read(p, bank, off + 4),
			cp12_read(p, bank, off + 8), cp12_read(p, bank, off + 12),
			cp12_read(p, bank, off + 16), cp12_read(p, bank, off + 20),
			cp12_read(p, bank, off + 24), cp12_read(p, bank, off + 28));
}

static inline void cp12_regs_dump(struct cp12 *p, const char *tag)
{
	static const struct { enum cp12_bank bank; const char *name; } b[] = {
		{ RAW_OUTER, "RAW_OUT" }, { RAW_INNER, "RAW_IN" }, { RMS_OUTER, "RMS_OUT" },
		{ RMS_INNER, "RMS_IN" }, { YUV_OUTER, "YUV_OUT" }, { YUV_INNER, "YUV_IN" },
	};
	unsigned int i, off;

	if (!p->raw_ready)
		return;
	for (i = 0; i < ARRAY_SIZE(b); i++) {
		if (b[i].bank > RAW_INNER && !p->power_verified)
			continue;
		for (off = 0; off < 0x100; off += 0x20)
			pr_info("cp12 regs %s %s %03x: %08x %08x %08x %08x %08x %08x %08x %08x\n",
				tag, b[i].name, off,
				cp12_read(p, b[i].bank, off), cp12_read(p, b[i].bank, off + 4),
				cp12_read(p, b[i].bank, off + 8), cp12_read(p, b[i].bank, off + 12),
				cp12_read(p, b[i].bank, off + 16), cp12_read(p, b[i].bank, off + 20),
				cp12_read(p, b[i].bank, off + 24), cp12_read(p, b[i].bank, off + 28));
	}
	cp12_regs_dump_range(p, RAW_OUTER, "RAW_OUT", 0x0100, 0x0200);
	cp12_regs_dump_range(p, RAW_INNER, "RAW_IN", 0x0100, 0x0200);
	cp12_regs_dump_range(p, RAW_OUTER, "RAW_OUT", 0x0400, 0x0500);
	cp12_regs_dump_range(p, RAW_INNER, "RAW_IN", 0x0400, 0x0500);
	cp12_regs_dump_range(p, RAW_OUTER, "RAW_OUT", 0x2c40, 0x2c80);
	cp12_regs_dump_range(p, RAW_OUTER, "RAW_OUT", 0x4060, 0x40c0);
	cp12_regs_dump_range(p, RAW_INNER, "RAW_IN", 0x4060, 0x40c0);
	if (!p->power_verified)
		return;
	cp12_regs_dump_range(p, YUV_OUTER, "YUV_OUT", 0x4060, 0x40c0);
	cp12_regs_dump_range(p, YUV_INNER, "YUV_IN", 0x4060, 0x40c0);
	cp12_regs_dump_range(p, CAMSYS_MAIN, "CAM_MAIN", 0x0000, 0x0400);
}

static inline void am15_log_handoff(struct cp12 *p, const char *phase)
{
	enum cp12_bank bank;

	if (!p->raw_ready)
		return;
	for (bank = RAW_OUTER; bank <= RAW_INNER; bank++) {
		u32 path = cp12_read(p, bank, 0x0710);
		u32 sen_in_lsb = path & GENMASK(2, 0);

		pr_info("am15 %s RAW_%s SEN_MODE=%08x PATH_CFG=%08x SEN_IN_LSB=%u GRAB_X=%08x GRAB_Y=%08x "
			"SCENARIO_CTL=%08x SCENARIO_MODE=%08x DC_STAG_CTL=%08x DCIF2_CTL=%08x\n",
			phase, bank == RAW_OUTER ? "OUT" : "IN",
			cp12_read(p, bank, 0x0700), path, sen_in_lsb,
			cp12_read(p, bank, 0x0708), cp12_read(p, bank, 0x070c),
			cp12_read(p, bank, 0x00d0), cp12_read(p, bank, 0x00d8),
			cp12_read(p, bank, 0x00dc), cp12_read(p, bank, 0x00e4));
	}
	if (p->power_verified && p->ops->log_pcsr)
		p->ops->log_pcsr(p, phase);
}

/* CP12 Am4: log both views of the TG enables around each step. */
static inline void cp12_tg_log(struct cp12 *p, const char *step)
{
	pr_info("cp12 tg step=%s cmos=%08x/%08x vf=%08x/%08x db=%08x state=%08x/%08x\n", step,
		cp12_read(p, RAW_OUTER, CP12_TG_CMOS), cp12_read(p, RAW_INNER, CP12_TG_CMOS),
		cp12_read(p, RAW_OUTER, CP12_TG_VF), cp12_read(p, RAW_INNER, CP12_TG_VF),
		cp12_read(p, RAW_OUTER, CP12_TG_DB),
		cp12_read(p, RAW_OUTER, CP12_TG_STATE), cp12_read(p, RAW_INNER, CP12_TG_STATE));
}

static inline int cp12_admit(void *data)
{
	struct cp12 *p = data;

	/* Executed under the bank owner's locks. No writes or sleeps. */
	return cp12_tg_off(p) && !cp12_read(p, RAW_OUTER, 0x10) &&
	       !cp12_read(p, RAW_INNER, 0x10) && !cp12_read(p, YUV_OUTER, 0x10) &&
	       !cp12_read(p, YUV_INNER, 0x10) ? 0 : -EBUSY;
}

static inline u32 cp12_sample_errors(struct cp12 *p)
{
	p->errors[0] |= cp12_read(p, YUV_OUTER, CP12_Y_BASE + CP12_DMA_ERR) & 0xffff;
	p->errors[1] |= cp12_read(p, YUV_OUTER, CP12_UV_BASE + CP12_DMA_ERR) & 0xffff;
	return p->errors[0] | p->errors[1];
}

static inline void cp12_diagnostics(struct cp12 *p)
{
	static const struct {
		enum cp12_bank bank;
		const char *name;
		unsigned int groups;
	} blocks[] = {
		{ RAW_OUTER, "RAW", 6 }, { RMS_OUTER, "RMS", 3 }, { YUV_OUTER, "YUV", 6 },
	};
	unsigned int b, i;

	for (b = 0; b < ARRAY_SIZE(blocks); b++) {
		enum cp12_bank bank = blocks[b].bank;

		if (!p->raw_ready || (bank != RAW_OUTER && !p->guard_passed))
			break;
		for (i = 0; i < blocks[b].groups; i++)
			pr_info("cp12 diag bank=%s group=%u req=%08x rdy=%08x\n",
				blocks[b].name, i + 1, cp12_read(p, bank, 0x340 + 4 * i),
				cp12_read(p, bank, 0x360 + 4 * i));
		pr_info("cp12 diag bank=%s dbg_port=%08x\n", blocks[b].name,
			cp12_read(p, bank, 0x3f4));
	}
	if (p->raw_ready)
		pr_info("cp12 diag imgo_error=%04x tg=%08x frame_size=%08x\n",
			cp12_read(p, RAW_OUTER, 0x4794) & 0xffff,
			cp12_read(p, RAW_OUTER, CP12_TG_STATE), p->frame_size);
	if (p->guard_passed) {
		if (p->vf_attempted)
			cp12_sample_errors(p);
		pr_info("cp12 diag y=%04x uv=%04x ostd=%08x int_ostd=%08x port=%08x\n",
			p->errors[0], p->errors[1],
			cp12_read(p, LARB17, CP12_OSTD), cp12_read(p, LARB17, CP12_INT_OSTD),
			cp12_read(p, LARB17, CP12_PORT));
	}
}

static inline int cp12_latch_gate(struct cp12 *p)
{
	const struct {
		enum cp12_bank bank;
		u16 off;
		u32 value;
	} expected[] = {
		{ RAW_INNER, 0, 3 }, { RMS_INNER, 0, 0x41 }, { YUV_INNER, 8, 0x605f },
		{ YUV_INNER, 0xc, 0x4303 }, { YUV_INNER, 0x10, CP12_YUV_WRITERS },
		{ YUV_INNER, CP12_Y_BASE, lower_32_bits(p->iova) },
	};
	unsigned int i;
	bool equal = true;

	for (i = 0; i < ARRAY_SIZE(expected); i++) {
		u32 actual = cp12_read(p, expected[i].bank, expected[i].off);
  u32 want=expected[i].value;
  if(p->full_image && p->image_applied && expected[i].off<0x18) {
   unsigned int j;
   for(j=0;j<ARRAY_SIZE(am31_dest);j++)
    if(am31_dest[j].bank+1==expected[i].bank && am31_dest[j].off==expected[i].off) {want=p->image_words[j];break;}
  }

		pr_info("cp12 latch bank=%u offset=%04x actual=%08x expected=%08x\n",
			expected[i].bank, expected[i].off, actual, want);
		equal &= actual == want;
	}
	return equal && cp12_healthy(p) ? 0 : -EIO;
}

static inline unsigned int cp12_frames(struct cp12 *p)
{
	u32 state = cp12_read(p, RAW_OUTER, CP12_TG_STATE);
	u8 received = (state >> 16) - (p->tg_before >> 16);
	u8 forwarded = (state >> 24) - (p->tg_before >> 24);

	return max(received, forwarded);
}

static inline bool cp12_frame_size_ok(const struct cp12 *p)
{
	u32 preview_size = CP12_TG_GRAB_X(GC16B3C_PREVIEW_WIDTH) | GC16B3C_PREVIEW_HEIGHT;

	if (p->tg_bus8 && p->stock_input)
  return p->frame_size == ((GC16B3C_PREVIEW_WIDTH << 16) | GC16B3C_PREVIEW_HEIGHT) ||
         p->frame_size == ((GC16B3C_PREVIEW_WIDTH << 16) | (GC16B3C_PREVIEW_HEIGHT + 1));
	if (p->tg_bus8)
  return p->frame_size == ((CP12_SRC_WIDTH << 16) | (CP12_TG_FRAME_SIZE & 0xffff));
 if (!p->stock_geometry)
		return p->frame_size == CP12_TG_FRAME_SIZE;
	/* The previous mode counted one extra line. Check both encodings for preview. */
	return p->frame_size == preview_size || p->frame_size == preview_size + 1;
}

/* All extra writes are explicit Am21 variants, after the existing power/guard gates. */
static inline unsigned int am21_count(struct cp12 *p) { return p->dcm_off ? 19 : 3; }
static inline void am21_target(struct cp12 *p, unsigned int i, enum cp12_bank *b, u16 *o)
{
 if (p->dcm_off) {
  *b = i < 8 ? RAW_OUTER : i < 11 ? RMS_OUTER : YUV_OUTER;
  *o = 0x300 + 4 * (i < 8 ? i : i < 11 ? i - 8 : i - 11);
 } else {
  *b = RAW_OUTER;
  *o = i == 0 ? 0x410 : i == 1 ? 0x440 : 0x94;
 }
}
/* The pinned isp7sp header has offsets but no DCM field lists, including
 * no definitions for the brief-authorized YUV 0x318/0x31c. All 19 words use
 * the approved one-all-ones-write / stable-two-read fallback.
 * header_mask remains an argument so a future documented field list can be
 * used without changing discovery or masked comparison semantics. */
static inline int am21_dcm_word(struct cp12 *p, enum cp12_bank b, u16 o,
                               u32 saved, u32 header_mask)
{
 u32 mask = header_mask, first = 0, second = 0, written, read;
 int ret;

 if (!header_mask) {
  ret = cp12_write(p, b, o, ~0U);
  first = cp12_read(p, b, o);
  second = cp12_read(p, b, o);
  pr_info("cp12 am21 G discover bank=%u off=%04x saved=%08x written=ffffffff read=%08x second=%08x result=%d\n",
          b, o, saved, first, second, ret ?: (first == second ? 0 : -EIO));
  if (ret || first != second)
   return ret ?: -EIO;
  mask = first;
 }
 written = saved | mask;
 ret = cp12_write(p, b, o, written);
 read = cp12_read(p, b, o);
 ret = ret ?: ((read & mask) == mask ? 0 : -EIO);
 pr_info("cp12 am21 G word bank=%u off=%04x saved=%08x mask=%08x written=%08x read=%08x source=%s result=%d\n",
         b, o, saved, mask, written, read, header_mask ? "header" : "stable-readback", ret);
 return ret;
}
static inline int am21_apply(struct cp12 *p)
{
 unsigned int i;
 enum cp12_bank b;
 u16 o;
 int ret;
 if (!p->dcm_off && !p->vendor_init) return 0;
 for (i = 0; i < am21_count(p); i++) {
  am21_target(p, i, &b, &o);
  p->am21_saved_words[i] = cp12_read(p, b, o);
 }
 p->am21_saved = true;
 for (i = 0; i < am21_count(p); i++) {
  u32 value = p->dcm_off ? ~0U : i < 2 ? 0x11 : p->vendor_done;
  am21_target(p, i, &b, &o);
  if (p->dcm_off) {
   ret = am21_dcm_word(p, b, o, p->am21_saved_words[i], 0);
   if (ret) return ret;
  } else {
   ret = cp12_write(p, b, o, value);
   if (ret || cp12_read(p, b, o) != value) return ret ?: -EIO;
  }
 }
 pr_info("cp12 am21 apply variant=%c words=%u verified=1\n", p->dcm_off ? 'G' : 'H', am21_count(p));
 return 0;
}
static inline int am21_restore(struct cp12 *p)
{
 unsigned int i;
 enum cp12_bank b;
 u16 o;
 int ret = 0, step;
 if (!p->am21_saved) return 0;
 for (i = 0; i < am21_count(p); i++) {
  am21_target(p, i, &b, &o);
  step = cp12_write(p, b, o, p->am21_saved_words[i]);
  {
   u32 read = cp12_read(p, b, o);
   if (read != p->am21_saved_words[i]) step = step ?: -EIO;
   pr_info("cp12 am21 restore-word variant=%c bank=%u off=%04x saved=%08x written=%08x read=%08x result=%d\n",
           p->dcm_off ? 'G' : 'H', b, o, p->am21_saved_words[i], p->am21_saved_words[i], read, step);
  }
  ret = ret ?: step;
 }
 pr_info("cp12 am21 restore variant=%c words=%u result=%d\n", p->dcm_off ? 'G' : 'H', am21_count(p), ret);
 if (!ret) p->am21_saved = false;
 return ret;
}
static inline void am21_capture(struct cp12 *p, struct am20_frame *f)
{
 unsigned int i, j;
 struct am21_sample *s = &f->status;
 const enum cp12_bank b[] = { RAW_OUTER, RMS_OUTER, YUV_OUTER };
 if (!p->am21) return;
 for (i = 0; i < 9; i++) s->ccu[i] = cp12_read(p, RAW_OUTER, 0x204 + i * 8);
 for (i = 0; i < 2; i++) {
  enum cp12_bank bank = i ? YUV_OUTER : RAW_OUTER;
  for (j = 0; j < 6; j++) {
   /* STATUS is destructive: reuse the poll's single read of INT1. */
   s->main[i][j] = j == 0 && p->vf_attempted ? p->pending_int[i] : cp12_read(p, bank, 0x104 + j * 16);
   s->mainx[i][j] = i == 1 && j == 1 ? f->int2 : cp12_read(p, bank, 0x108 + j * 16);
  }
  p->pending_int[i] = 0;
 }
 for (i = 0; i < 3; i++) {
  for (j = 0; j < (i ? 3 : 8); j++) s->dcm[i][j] = cp12_read(p, b[i], 0x320 + j * 4);
  for (j = 0; j < 16; j++) s->reqrdy[i][j] = cp12_read(p, b[i], 0x340 + j * 4);
 }
 /* Every header-defined skip bit, and CQI_R1..R4 OTF underflow. */
 if ((s->ccu[6] & 0x102f2000) || (s->ccu[7] & 0xf00)) p->status_stop = true;
}
static inline void am21_report(struct cp12 *p)
{
 unsigned int n, i, j;
 if (!p->am21) return;
 for (n = 0; n < p->tg_records; n++) {
  struct am21_sample *s = &p->tg_frame[n].status;
  for (i = 0; i < 9; i++)
   pr_info("cp12 am21 record=%u RAW CCU_INT%u_STATUS off=%03x value=%08x\n", n, i+1, 0x204+i*8, s->ccu[i]);
  for (i = 0; i < ARRAY_SIZE(am21_ccu_fields); i++)
   if (s->ccu[(am21_ccu_fields[i].off-0x204)/8] & BIT(am21_ccu_fields[i].bit))
    pr_info("cp12 am21 record=%u field=%s\n", n, am21_ccu_fields[i].name);
  for (i = 0; i < 2; i++)
   for (j = 0; j < 6; j++)
    pr_info("cp12 am21 record=%u %s INT%u_STATUS=%08x STATUSX=%08x\n", n, i ? "YUV" : "RAW", j+1, s->main[i][j], s->mainx[i][j]);
  for (i = 0; i < 3; i++) {
   for (j = 0; j < (i ? 3 : 8); j++)
    pr_info("cp12 am21 record=%u bank=%u DCM_STATUS off=%03x value=%08x\n", n,i,0x320+j*4,s->dcm[i][j]);
   for (j = 0; j < 16; j++)
    pr_info("cp12 am21 record=%u bank=%u %s%u off=%03x value=%08x\n",n,i,j<8 ? "REQ" : "RDY",(j%8)+1,0x340+j*4,s->reqrdy[i][j]);
  }
 }
 pr_info("cp12 am21 stop_skip_cqi=%u\n", p->status_stop);
}

/* Only YUV outer 0x4070 is written. Preserve bit 24 in every selection. */
static inline int am20_capture(struct cp12 *p)
{
	static const u32 sels[] = { 0x0200, 0x0300, 0x0201, 0x0301 };
	struct am20_frame *f;
	unsigned int i;
	int ret;

	if (p->tg_records >= ARRAY_SIZE(p->tg_frame))
		return -EOVERFLOW;
	f = &p->tg_frame[p->tg_records++];
	f->ns = ktime_to_ns(p->ops->now(p));
	f->frames = p->frames;
	f->size = cp12_read(p, RAW_OUTER, 0x0738);
	for (i = 0; i < ARRAY_SIZE(f->obc); i++)
		f->obc[i] = cp12_read(p, RAW_OUTER, 0x1004 + 4 * i);
	if (!p->selector_saved) {
		p->selector = cp12_read(p, YUV_OUTER, 0x4070);
		p->selector_saved = true;
	}
	for (i = 0; i < ARRAY_SIZE(sels); i++) {
		u32 sel = (p->selector & BIT(24)) | sels[i];

		ret = cp12_write(p, YUV_OUTER, 0x4070, sel);
		if (ret || cp12_read(p, YUV_OUTER, 0x4070) != sel)
			return ret ?: -EIO;
		f->writer[i] = cp12_read(p, YUV_OUTER, 0x4074);
	}
	f->int2 = cp12_read(p, YUV_OUTER, 0x0118);
 am21_capture(p, f);
 return p->status_stop ? -ECANCELED : 0;
}

static inline int am20_selector_restore(struct cp12 *p)
{
	int ret;

	if (!p->selector_saved)
		return 0;
	ret = cp12_write(p, YUV_OUTER, 0x4070, p->selector);
	if (cp12_read(p, YUV_OUTER, 0x4070) != p->selector)
		ret = ret ?: -EIO;
	pr_info("cp12 am20 selector restored saved=%08x result=%d\n", p->selector, ret);
	if (!ret)
		p->selector_saved = false;
	return ret;
}

static inline void am20_sample(struct cp12 *p)
{
	unsigned int view;

	for (view = 0; view < 2; view++) {
		u32 state = cp12_read(p, view ? RAW_INNER : RAW_OUTER, CP12_TG_STATE);
		struct am20_bin *b = &p->tg_hist[view][(state >> 1) & 3];
		u64 ns = ktime_to_ns(p->ops->now(p));

		if (!b->count++)
			b->first_ns = ns;
		b->last_ns = ns;
	}
	p->tg_samples++;
}

static inline void am20_report(struct cp12 *p)
{
	unsigned int view, bin, i;

	if (!p->tg_probe)
		return;
	for (view = 0; view < 2; view++)
		for (bin = 0; bin < 4; bin++) {
			struct am20_bin *b = &p->tg_hist[view][bin];

			pr_info("cp12 am20 hist view=%u req=%u rdy=%u count=%llu first_ns=%llu last_ns=%llu\n",
				view, bin >> 1, bin & 1, b->count, b->first_ns, b->last_ns);
		}
	for (i = 0; i < p->tg_records; i++) {
		struct am20_frame *f = &p->tg_frame[i];

		pr_info("cp12 am20 frame record=%u ns=%llu frames=%u size=%08x obc=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x writer=%08x/%08x/%08x/%08x int2=%08x bits10_9=%x\n",
			i, f->ns, f->frames, f->size, f->obc[0], f->obc[1], f->obc[2], f->obc[3],
			f->obc[4], f->obc[5], f->obc[6], f->obc[7],
			f->writer[0], f->writer[1], f->writer[2], f->writer[3], f->int2, (f->int2 >> 9) & 3);
	}
}

static inline int am20_toggle(struct cp12 *p)
{
	int ret = cp12_modify(p, RAW_OUTER, 0x0060, BIT(4), 0);
	u32 clear = cp12_read(p, RAW_OUTER, 0x0060), set;

	if (ret || (clear & BIT(4)))
		return ret ?: -EIO;
	ret = cp12_modify(p, RAW_OUTER, 0x0060, BIT(4), BIT(4));
	set = cp12_read(p, RAW_OUTER, 0x0060);
	pr_info("cp12 am20 late DB toggle clear=%08x set=%08x result=%d\n", clear, set, ret);
	return ret ?: ((set & BIT(4)) ? 0 : -EIO);
}

static inline int am31_apply(struct cp12 *p);
static inline void am43_sample_due(struct cp12 *p)
{
 struct am43_sample *s;
 s64 us;

 if (!p->q2_trace || p->q2_samples >= ARRAY_SIZE(am43_targets_us))
  return;
 us = ktime_us_delta(p->ops->now(p), p->q2_start);
 if (us < am43_targets_us[p->q2_samples])
  return;
 s = &p->q2_trace_data[p->q2_samples++];
 s->us = us;
 s->tg_state = cp12_read(p, RAW_OUTER, CP12_TG_STATE);
 s->tg_error_count = cp12_read(p, RAW_OUTER, AM34_TG_FRM_CNT);
 s->frame_size = cp12_read(p, RAW_OUTER, 0x738);
 s->req1 = cp12_read(p, RAW_OUTER, 0x340);
 s->rdy1 = cp12_read(p, RAW_OUTER, 0x360);
 s->req6 = cp12_read(p, RAW_OUTER, 0x354);
 s->rdy6 = cp12_read(p, RAW_OUTER, 0x374);
}

static inline void am43_report(const struct cp12 *p)
{
 unsigned int i;
 for (i = 0; i < p->q2_samples; i++) {
  const struct am43_sample *s = &p->q2_trace_data[i];
  pr_info("cp12 am43 sample=%u us=%lld tg=%08x err_cnt=%08x size=%08x req1=%08x rdy1=%08x req6=%08x rdy6=%08x\n",
          i, s->us, s->tg_state, s->tg_error_count, s->frame_size,
          s->req1, s->rdy1, s->req6, s->rdy6);
 }
}

#include "am47-imgo-debug.h"
#include "am49-rawi.h"
#include "am52-trace.h"
#define AM58_MAX_CREDITS 16
/* Am58: vendor rwfbc_inc_setup() for YUV: WFBC_INC = WFBC_EN, a command write. */
static int am58_credit(struct cp12 *p)
{
 u32 en;
 int ret;

 if (!p->yuv_credit || p->am58_credits >= AM58_MAX_CREDITS || !cp12_healthy(p))
  return -EIO;
 en = cp12_read(p, YUV_OUTER, CP12_WFBC_EN);
 if (!en || (en & ~GENMASK(22, 0)))
  return -EIO;
 ret = cp12_write(p, YUV_OUTER, CP12_WFBC_INC, en);
 p->am58_credits++;
 return ret;
}
static inline unsigned int cp12_imgo_row(const struct cp12 *p) { return p->imgo_narrow ? AM56_IMGO_ROW : p->imgo_wide ? AM55_IMGO_ROW : AM41_IMGO_ROW; }
static inline unsigned int cp12_imgo_stride(const struct cp12 *p) { return p->imgo_narrow ? AM56_IMGO_STRIDE : p->imgo_wide ? AM55_IMGO_STRIDE : AM41_IMGO_STRIDE; }
static inline unsigned int cp12_imgo_rows(const struct cp12 *p) { return p->imgo_full ? AM57_IMGO_ROWS : p->imgo_narrow ? AM56_IMGO_ROWS : p->imgo_wide ? AM55_IMGO_ROWS : AM41_IMGO_ROWS; }
/* Am57 layout: IMGO spans slots 5-7; LTMSHO and FHO move into the unused tail of slot 4. */
static inline unsigned int cp12_stats_off(const struct cp12 *p, unsigned int i)
{
 if (p->imgo_full && i == 5) return AM57_LTMSHO_OFF;
 if (p->imgo_full && i == 6) return AM57_FHO_OFF;
 return i * AM33_STATS_SLOT;
}
static inline unsigned int cp12_stats_end(const struct cp12 *p, unsigned int i)
{
 if (p->imgo_full && i == 4) return AM57_LTMSHO_OFF;
 if (p->imgo_full && i == 5) return AM57_FHO_OFF;
 if (p->imgo_full && i == 6) return AM57_IMGO_SLOT * AM33_STATS_SLOT;
 return (i + 1) * AM33_STATS_SLOT;
}
static inline unsigned int cp12_imgo_off(const struct cp12 *p)
{
 return (p->imgo_full ? AM57_IMGO_SLOT : AM35_LSCI_SLOT) * AM33_STATS_SLOT;
}
static inline unsigned int cp12_payload_bytes(const struct cp12 *p)
{
 return p->imgo_full ? AM57_IMGO_EXTENT : SZ_64K;
}
static inline unsigned int cp12_imgo_extent(const struct cp12 *p) { return cp12_imgo_stride(p) * cp12_imgo_rows(p); }

static inline int cp12_poll_frame(struct cp12 *p)
{
	ktime_t deadline = ktime_add_ms(p->ops->now(p), 1000);
	bool inner_vf = false;
	ktime_t vf_at = 0;
	int ret;

	do {
		if (!inner_vf && (cp12_read(p, RAW_INNER, CP12_TG_VF) & BIT(0))) {
			inner_vf = true;
			vf_at = p->ops->now(p);
			if (!p->tg_probe)
				cp12_tg_log(p, "inner-vf-latched");
		}
		{
   u32 raw = cp12_read(p, RAW_OUTER, CP12_RAW_INT);
   u32 yuv = cp12_read(p, YUV_OUTER, CP12_YUV_INT);
   p->raw_status |= raw; p->yuv_status |= yuv;
   p->pending_int[0] |= raw; p->pending_int[1] |= yuv;
  }
		p->frame_size = cp12_read(p, RAW_OUTER, 0x738);
		p->frames = cp12_frames(p);
		am43_sample_due(p);
		if (p->imgo_debug) {
			ret = am47_poll(p);
			if (ret)
				return ret;
		}
		if (p->am52) {
			ret = am52_poll(p);
			if (ret)
				return ret;
		}
		if (p->yuv_credit == 2 && p->frames != p->am58_last_frames) {
			p->am58_last_frames = p->frames;
			if (p->am58_credits < AM58_MAX_CREDITS) {
				ret = am58_credit(p);
				if (ret)
					return ret;
			}
		}
		if (p->tg_probe) {
			am20_sample(p);
			if (p->frames != p->tg_last_frames) {
				p->tg_last_frames = p->frames;
				ret = am20_capture(p);
				if (ret)
					return ret;
			}
		}
		if (!cp12_no_ostd(p))
			p->ostd_seen = true;
		/* Am5: sample the request/ready chain once while a frame is streaming. */
		/* Am20 keeps printk and bulk dumps outside the tight VF sampling loop. */
		if (inner_vf && !p->mid_sampled &&
		    ktime_after(p->ops->now(p), ktime_add_ms(vf_at, 15))) {
			p->mid_sampled = true;
			if (!p->tg_probe) {
				pr_info("cp12 mid-frame raw_int=%08x yuv_int=%08x frames=%u\n",
					p->raw_status, p->yuv_status, p->frames);
				cp12_tg_log(p, "mid-frame");
				cp12_diagnostics(p);
				cp12_topdebug_dump(p, "mid");
			}
			if (p->fbc_probe && cp12_fbc_sample(p, "mid") &&
			    cp12_healthy(p) && !(p->raw_status & CP12_RAW_ERRORS) &&
			    !(p->yuv_status & (CP12_YUV_DONE | CP12_YUV_DMA_ERROR)) &&
			    p->frames <= 3) {
				/* A command strobe, with no read-modify-write or writeback on stop. */
				int ret = cp12_write(p, YUV_OUTER, CP12_FBC_RCNT_INC,
						     CP12_YUV_WRITERS);

				pr_info("cp12 fbc mid strobe mask=%08x result=%d\n",
					CP12_YUV_WRITERS, ret);
				cp12_fbc_sample(p, "after-rcnt-inc");
				if (ret)
					return ret;
			}
			if (!p->tg_probe)
				cp12_regs_dump(p, "mid");
		}
		if (!cp12_healthy(p) || p->raw_status & CP12_RAW_ERRORS ||
		    p->yuv_status & CP12_YUV_DMA_ERROR)
			return -EIO;
		if(p->per_frame_cq && p->ops->sof_result(p)) return p->ops->sof_result(p);
		if (p->frames > 3)
			return -EOVERFLOW;
		if (p->frames >= 1 && (!p->per_frame_cq || p->sof_reapplies>=3) &&
		    p->yuv_status & CP12_YUV_DONE && cp12_no_ostd(p))
			return cp12_frame_size_ok(p) ? 0 : -ERANGE;
		if (p->tg_probe)
			p->ops->tight_pause(p);
		else
			p->ops->pause(p);
	} while (ktime_before(p->ops->now(p), deadline));
	return -ETIMEDOUT;
}

static inline int cp12_quiet(struct cp12 *p, bool tg_was_on)
{
	unsigned int i, consecutive = 0;

	for (i = 0; i < 100; i++) {
		bool idle = cp12_tg_off(p) && cp12_no_ostd(p) &&
			!(cp12_read(p, YUV_OUTER, 0x10) | cp12_read(p, YUV_INNER, 0x10)) &&
			!cp12_read(p, RAW_OUTER, 0x10) && !cp12_read(p, RAW_INNER, 0x10);

		if (!cp12_healthy(p))
			return -EIO;
		if (tg_was_on)
			idle &= (cp12_read(p, RAW_OUTER, CP12_TG_STATE) & CP12_TG_IDLE_MASK) == CP12_TG_IDLE &&
				(cp12_read(p, RAW_INNER, CP12_TG_STATE) & CP12_TG_IDLE_MASK) == CP12_TG_IDLE;
		consecutive = idle ? consecutive + 1 : 0;
		if (consecutive == 3)
			return 0;
		p->ops->pause(p);
	}
	return -ETIMEDOUT;
}

static inline int cp12_startup_apply(struct cp12 *p)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(cp12_halt_off); i++)
		p->halt_saved[i] = cp12_read(p, CAMSYS_MAIN, cp12_halt_off[i]);
	for (i = 0; i < ARRAY_SIZE(cp12_ll); i++)
		p->ll_saved[i] = cp12_read(p, cp12_ll[i].bank, cp12_ll[i].off);
	p->cq_saved = cp12_read(p, RAW_OUTER, 0x400);
	if (p->priority_variant) {
		p->priority_saved = cp12_read(p, CAMSYS_MAIN, 0x328);
		p->priority_saved_valid = true;
	}
	p->startup_saved = true;
	pr_info("cp12 startup saved halt=%08x/%08x/%08x/%08x/%08x ll=%08x/%08x/%08x/%08x cq=%08x\n",
		p->halt_saved[0], p->halt_saved[1], p->halt_saved[2], p->halt_saved[3], p->halt_saved[4],
		p->ll_saved[0], p->ll_saved[1], p->ll_saved[2], p->ll_saved[3], p->cq_saved);
	for (i = 0; i < ARRAY_SIZE(cp12_halt_off) && !ret; i++)
		ret = cp12_write(p, CAMSYS_MAIN, cp12_halt_off[i], cp12_halt_val[i]);
	for (i = 0; i < ARRAY_SIZE(cp12_ll) && !ret; i++)
		ret = cp12_write(p, cp12_ll[i].bank, cp12_ll[i].off, 0xffff);
	ret = ret ?: cp12_write(p, RAW_OUTER, 0x400, 0x16);
	if (!ret && p->priority_variant) {
		u32 read;
		ret = cp12_write(p, CAMSYS_MAIN, 0x328, 0xe0);
		read = cp12_read(p, CAMSYS_MAIN, 0x328);
		ret = ret ?: (read == 0xe0 ? 0 : -EIO);
		pr_info("cp12 am38 Y priority saved=%08x written=000000e0 read=%08x result=%d\n",
			p->priority_saved, read, ret);
	}
	return ret;
}

static inline int cp12_startup_restore(struct cp12 *p)
{
	unsigned int i;
	int ret = 0;

	if (!p->startup_saved)
		return 0;
	for (i = 0; i < ARRAY_SIZE(cp12_halt_off); i++)
		ret = cp12_write(p, CAMSYS_MAIN, cp12_halt_off[i], p->halt_saved[i]) ?: ret;
	for (i = 0; i < ARRAY_SIZE(cp12_ll); i++)
		ret = cp12_write(p, cp12_ll[i].bank, cp12_ll[i].off, p->ll_saved[i]) ?: ret;
	ret = cp12_write(p, RAW_OUTER, 0x400, p->cq_saved) ?: ret;
	if (p->priority_saved_valid) {
		int step = cp12_write(p, CAMSYS_MAIN, 0x328, p->priority_saved);
		u32 read = cp12_read(p, CAMSYS_MAIN, 0x328);
		step = step ?: (read == p->priority_saved ? 0 : -EIO);
		pr_info("cp12 am38 Y priority restore saved=%08x read=%08x result=%d\n",
			p->priority_saved, read, step);
		ret = ret ?: step;
		if (!step) p->priority_saved_valid = false;
	}
	for (i = 0; i < ARRAY_SIZE(cp12_halt_off); i++)
		if (cp12_read(p, CAMSYS_MAIN, cp12_halt_off[i]) != p->halt_saved[i])
			ret = ret ?: -EIO;
	pr_info("cp12 startup restored ret=%d\n", ret);
	if (!ret)
		p->startup_saved = false;
	return ret;
}

/* Am22 I changes only TG bus width, as part of the existing CMOS enable. */
static inline int am22_tg_enable(struct cp12 *p)
{
 u32 read;
 int ret;
 p->tg_mode_original = cp12_read(p, RAW_OUTER, CP12_TG_CMOS);
 if (p->stock_input) {
  p->tg_err_original = cp12_read(p, RAW_OUTER, AM34_TG_ERR_CTL);
  p->tg_ts_original = cp12_read(p, RAW_OUTER, AM34_TG_TS_CTL);
 }
 p->tg_mode_saved = true;
 ret = cp12_write(p, RAW_OUTER, CP12_TG_CMOS, CP12_TG_MODE(p));
 read = cp12_read(p, RAW_OUTER, CP12_TG_CMOS);
 ret = ret ?: (read == CP12_TG_MODE(p) ? 0 : -EIO);
 pr_info("cp12 am22 I apply saved=%08x written=%08x read=%08x before_vf=%u result=%d\n",
         p->tg_mode_original, CP12_TG_MODE(p), read, !p->vf_attempted, ret);
 if (!ret && p->stock_input) {
  /* Am34 T: stock GRAB_ERR_EN (diagnostic only, no interrupt enable) and SOF-selected time stamp. */
  ret = cp12_write(p, RAW_OUTER, AM34_TG_ERR_CTL, 0x20);
  ret = ret ?: cp12_write(p, RAW_OUTER, AM34_TG_TS_CTL, 0x101);
  ret = ret ?: (cp12_read(p, RAW_OUTER, AM34_TG_ERR_CTL) == 0x20 &&
                cp12_read(p, RAW_OUTER, AM34_TG_TS_CTL) == 0x101 ? 0 : -EIO);
  pr_info("cp12 am34 T tg saved_err=%08x saved_ts=%08x grab=%08x/%08x result=%d\n",
          p->tg_err_original, p->tg_ts_original, cp12_read(p, RAW_OUTER, 0x0708),
          cp12_read(p, RAW_OUTER, 0x070c), ret);
 }
 return ret;
}

static inline int am22_tg_restore(struct cp12 *p)
{
 u32 read;
 int ret;
 if (!p->tg_mode_saved) return 0;
 if (p->stock_input) {
  int step;
  pr_info("cp12 am34 T tg final frm_cnt_st=%08x frmsize=%08x err_ctl=%08x\n",
          cp12_read(p, RAW_OUTER, AM34_TG_FRM_CNT), cp12_read(p, RAW_OUTER, 0x0738),
          cp12_read(p, RAW_OUTER, AM34_TG_ERR_CTL));
  ret = cp12_write(p, RAW_OUTER, AM34_TG_ERR_CTL, p->tg_err_original);
  step = cp12_write(p, RAW_OUTER, AM34_TG_TS_CTL, p->tg_ts_original);
  ret = ret ?: step;
  ret = ret ?: (cp12_read(p, RAW_OUTER, AM34_TG_ERR_CTL) == p->tg_err_original &&
                cp12_read(p, RAW_OUTER, AM34_TG_TS_CTL) == p->tg_ts_original ? 0 : -EIO);
  pr_info("cp12 am34 T tg restore result=%d\n", ret);
  if (ret) return ret;
 }
 ret = cp12_write(p, RAW_OUTER, CP12_TG_CMOS, p->tg_mode_original);
 read = cp12_read(p, RAW_OUTER, CP12_TG_CMOS);
 ret = ret ?: (read == p->tg_mode_original ? 0 : -EIO);
 pr_info("cp12 am22 I restore saved=%08x written=%08x read=%08x result=%d\n",
         p->tg_mode_original, p->tg_mode_original, read, ret);
 if (!ret) p->tg_mode_saved = false;
 return ret;
}

#include "am23-cq-format.h"
static const u16 am23_cq_registers[] = {
 0x400,0x408,0x410,0x440,0x414,0x418,0x41c,0x44c,0x450,0x458,0x150
};
static inline u32 am35_image_word(const struct cp12 *p, unsigned int i);
static inline int am29_reg_check(struct cp12 *p,u16 off,u32 expected,int ret)
{
 return ret ?: (cp12_read(p,RAW_OUTER,off)==expected ? 0 : -EIO);
}
static inline int am23_cq_run(struct cp12 *p)
{
 u32 values[] = { 0x16,~0U,0x11,0x11,lower_32_bits(p->cq_iova),upper_32_bits(p->cq_iova),
  am23_main_bytes(p->cq_table!=NULL),lower_32_bits(p->cq_iova+AM23_CQ_SUB_OFFSET),
  upper_32_bits(p->cq_iova+AM23_CQ_SUB_OFFSET),AM23_CQ_SUB_BYTES,0x11 };
 ktime_t until;
 unsigned int i;
 int ret;
 if (!p->cq_path) return 0;
 if (!p->cq_mapped || !p->armed || !p->ops->cq_publish || !p->ops->cq_integrity ||
     !p->cq_blob || !p->tg_bus8 || p->vf_attempted || !cp12_healthy(p)) return -EPERM;
 ret=am23_blob_build(p->cq_blob,p->cq_words,p->cq_iova,p->cq_bytes,CP12_TG_MODE(p),p->cq_table);
 ret=ret ?: am23_blob_validate(p->cq_blob,p->cq_words,p->cq_iova,p->cq_bytes,CP12_TG_MODE(p),p->cq_table);
 if(ret) return ret;
 ret=p->ops->cq_publish(p,p->cq_blob);
 ret=ret ?: p->ops->cq_integrity(p,p->cq_blob);
 if(ret) return ret;
 for(i=0;i<ARRAY_SIZE(am23_cq_registers);i++)
  p->cq_registers[i]=cp12_read(p,RAW_OUTER,am23_cq_registers[i]);
 p->cq_regs_saved=true;
 /* Clear stale read-clear status once, before arming this transaction. */
 p->cq_status=cp12_read(p,RAW_OUTER,0x154);
 p->cq_status=0;
 for(i=0;i<ARRAY_SIZE(am23_cq_registers);i++) {
  ret=cp12_write(p,RAW_OUTER,am23_cq_registers[i],values[i]);
  if(ret || cp12_read(p,RAW_OUTER,am23_cq_registers[i])!=values[i]) return ret ?: -EIO;
 }
 /* Publication callback barriers precede this vendor apply_cq trigger. */
 p->cq_inflight=true;
 ret=cp12_write(p,RAW_OUTER,0xb0,1);
 if(ret) return ret;
 until=ktime_add_ms(p->ops->now(p),100);
 do {
  if(!cp12_healthy(p)) return -EIO;
  p->cq_status |= cp12_read(p,RAW_OUTER,0x154);
  if((p->cq_status&0x11)==0x11) break;
  p->ops->pause(p);
 } while(ktime_before(p->ops->now(p),until));
 if((p->cq_status&0x11)!=0x11) return -ETIMEDOUT;
 p->cq_done=true; p->cq_inflight=false;
 ret=p->ops->cq_integrity(p,p->cq_blob);
 ret=ret ?: cp12_latch_gate(p);
 /* These three selector words have readable inner aliases. LUTs are not
  * assumed to support readback. No AP force-load is issued after CQ. */
 for(i=0;i<ARRAY_SIZE(am16_destinations);i++) {
  enum cp12_bank b=am16_destinations[i].bank;
  u16 off=am16_destinations[i].offset;
  if(!((b==RAW_OUTER && off==0x6c) ||
       ((b==RMS_OUTER || b==YUV_OUTER) && off==0x60))) continue;
  {
   u32 actual=cp12_read(p,b+1,off);
   pr_info("cp12 am24 CQ inner-check bank=%u off=%04x match=%u\n",b+1,off,actual==p->cq_words[i]);
   if(actual!=p->cq_words[i]) {
   pr_err("cp12 am23 CQ inner mismatch bank=%u off=%04x\n",b+1,off);
   ret=ret ?: -EIO;
   }
  }
 }
 if(cp12_read(p,RAW_OUTER,CP12_TG_CMOS)!=CP12_TG_MODE(p)) ret=ret ?: -EIO;
 pr_info("cp12 am23 CQ main_bytes=%u sub_bytes=%u done=%08x inner_result=%d\n",
         am23_main_bytes(p->cq_table!=NULL),AM23_CQ_SUB_BYTES,p->cq_status,ret);
 return ret;
}
/* Rebuild the payload from W's final image before any post-VF replay. */
static inline int am38_frame_blob(struct cp12 *p)
{
 unsigned int i,j,conflicts=0;
 int ret;
 if(!p->per_frame_cq) return 0;
 if(!p->image_applied || !p->cq_done || p->cq_inflight || p->vf_attempted) return -EPERM;
 for(i=0;i<ARRAY_SIZE(am16_destinations);i++) {
  u32 value=p->cq_words[i];
  for(j=0;j<ARRAY_SIZE(am31_dest);j++)
   if(am16_destinations[i].bank==am31_dest[j].bank &&
      am16_destinations[i].offset==am31_dest[j].off) {
    value=am35_image_word(p,j);break;
   }
  p->cq_frame_words[i]=value;
  if(value!=p->cq_words[i]) {
   enum cp12_bank bank=am16_destinations[i].bank;
   u16 off=am16_destinations[i].offset;
   if(!((bank==RAW_OUTER && (off==0x1048 || off==0x1050)) ||
        (bank==YUV_OUTER && off>=0x2000 && off<=0x2014 && !(off&3))))
    return -EINVAL;
   conflicts++;
  }
 }
 p->cq_conflicts=conflicts;
 if(conflicts!=8) return -EINVAL;
 ret=am23_blob_build(p->cq_blob,p->cq_frame_words,p->cq_iova,p->cq_bytes,CP12_TG_MODE(p),p->cq_table);
 ret=ret ?: am23_blob_validate(p->cq_blob,p->cq_frame_words,p->cq_iova,p->cq_bytes,CP12_TG_MODE(p),p->cq_table);
 /* Am38 fix: CQ memory must hold the rebuilt blob before VF. The SOF re-apply and the
  * end-of-run integrity check both compare CQ memory with p->cq_blob. The CQ is done
  * and idle here, so republishing is safe. */
 ret=ret ?: p->ops->cq_publish(p,p->cq_blob);
 ret=ret ?: p->ops->cq_integrity(p,p->cq_blob);
 pr_info("cp12 am38 X frame payload conflicts=%u rebuilt=%u published=%u result=%d\n",conflicts,!ret,!ret,ret);
 return ret;
}
static inline int am29_reapply(struct cp12 *p)
{
 u32 status=0;
 unsigned int i;
 ktime_t until;
 int ret;
 if(!p->per_frame_cq || !p->sof_active || !p->vf_attempted ||
    !p->cq_done || p->cq_inflight || p->sof_reapplies>=AM29_SOF_LIMIT ||
    !p->armed || !p->cq_mapped || !cp12_healthy(p)) return -EPERM;
 if(p->status_stop) return -ECANCELED;
 ret=am23_blob_validate(p->cq_blob,p->cq_frame_words,p->cq_iova,p->cq_bytes,CP12_TG_MODE(p),p->cq_table);
 ret=ret ?: p->ops->cq_integrity(p,p->cq_blob);
 ret=ret ?: p->ops->cq_publish(p,p->cq_blob);
 ret=ret ?: p->ops->cq_integrity(p,p->cq_blob);
 if(ret) return ret;
 p->ops->cq_irq_status(p);
 for(i=0;i<ARRAY_SIZE(am23_cq_registers);i++) {
  u16 off=am23_cq_registers[i];
  u32 v=off==0x400 ? 0x16 : off==0x408 ? ~0U :
    off==0x410 || off==0x440 || off==0x150 ? 0x11 :
    off==0x414 ? lower_32_bits(p->cq_iova) : off==0x418 ? upper_32_bits(p->cq_iova) :
    off==0x41c ? am23_main_bytes(true) : off==0x44c ? lower_32_bits(p->cq_iova+AM23_CQ_SUB_OFFSET) :
    off==0x450 ? upper_32_bits(p->cq_iova+AM23_CQ_SUB_OFFSET) : AM23_CQ_SUB_BYTES;
  ret=cp12_write(p,RAW_OUTER,off,v);
  ret=am29_reg_check(p,off,v,ret);if(ret) return ret;
 }
 p->cq_done=false;p->cq_inflight=true;p->sof_reapplies++;
 ret=cp12_write(p,RAW_OUTER,0xb0,1);
 if(ret) return ret;
 until=ktime_add_ms(p->ops->now(p),100);
 do {
  if(!cp12_healthy(p)) return -EIO;
  status|=p->ops->cq_irq_status(p);
  if((status&0x11)==0x11) break;
  p->ops->pause(p);
 } while(ktime_before(p->ops->now(p),until));
 p->cq_status=status;
 if((status&0x11)!=0x11) return -ETIMEDOUT;
 p->cq_done=true;p->cq_inflight=false;
 ret=p->ops->cq_integrity(p,p->cq_blob);
 if(!ret) {
  unsigned int w,outer=0,inner=0;
  for(w=0;w<AM36_TABLE_WORDS;w++) {
   outer+=cp12_read(p,RAW_OUTER,0x6000+4*w)!=p->cq_table[w];
   inner+=cp12_read(p,RAW_INNER,0x6000+4*w)!=p->cq_table[w];
  }
  pr_info("cp12 am38 X CQ done frame=%u load=%u outer_mismatch=%u inner_mismatch=%u of=%u inner_ltm=%u\n",
   cp12_frames(p),p->sof_reapplies,outer,inner,AM36_TABLE_WORDS,
   !!(cp12_read(p,RAW_INNER,0x08)&AM36_LTM_EN));
 }
 return ret;
}
static inline int am29_irq_off(struct cp12 *p)
{
 return p->sof_active ? p->ops->sof_stop(p) : 0;
}
static inline int am23_cq_restore(struct cp12 *p)
{
 unsigned int i;
 int ret=0,step;
 if(p->cq_inflight) return -EBUSY;
 if(!p->cq_regs_saved) return 0;
 /* Disable both readers before base/size and interrupt restoration. */
 ret=cp12_write(p,RAW_OUTER,0x410,0x10);
 ret=cp12_write(p,RAW_OUTER,0x440,0x10) ?: ret;
 if(cp12_read(p,RAW_OUTER,0x410)!=0x10 || cp12_read(p,RAW_OUTER,0x440)!=0x10) ret=ret ?: -EIO;
 for(i=0;i<ARRAY_SIZE(am23_cq_registers);i++) {
  step=cp12_write(p,RAW_OUTER,am23_cq_registers[i],p->cq_registers[i]);
  if(cp12_read(p,RAW_OUTER,am23_cq_registers[i])!=p->cq_registers[i]) step=step ?: -EIO;
  ret=ret ?: step;
 }
 pr_info("cp12 am23 CQ restore words=%u result=%d\n",(unsigned int)ARRAY_SIZE(am23_cq_registers),ret);
 if(!ret) p->cq_regs_saved=false;
 return ret;
}

static inline int am31_checked(struct cp12 *p,enum cp12_bank b,u16 off,u32 v)
{
 int ret=cp12_write(p,b,off,v);
 u32 read=cp12_read(p,b,off),diff=read^v;
 if(ret || diff) pr_info("cp12 am31-private bank=%u off=%04x written=%08x read=%08x diff=%08x write_result=%d\n",b,off,v,read,diff,ret);
 return ret ?: (diff ? -EIO : 0);
}
/* Am33 S: save, program and restore the seven statistics writers. */
static inline void am33_save(struct cp12 *p)
{
 unsigned int i,j;
 for(i=0;i<AM33_STATS_DMAS;i++) {
  for(j=0;j<AM33_SAVE_WORDS-1;j++) p->stats_saved[i][j]=cp12_read(p,RAW_OUTER,am33_dma_base[i]+j*4);
  p->stats_saved[i][AM33_SAVE_WORDS-1]=cp12_read(p,RAW_OUTER,am33_fbc_ctl1[i]);
 }
 if(p->lsci) {
  for(j=0;j<AM35_LSCI_WORDS;j++) p->lsci_saved[j]=cp12_read(p,RAW_OUTER,AM35_LSCI_BASE+j*4);
  p->lsci_saved_valid=true;
 }
 if(p->imgo) {
  for(j=0;j<AM41_IMGO_SAVE;j++) p->imgo_saved[j]=cp12_read(p,RAW_OUTER,AM41_IMGO_BASE+j*4);
  p->imgo_saved[AM41_IMGO_SAVE]=cp12_read(p,RAW_OUTER,AM41_IMGO_FBC);
  p->imgo_saved_valid=true;
 }
 p->stats_saved_valid=true;
}
static inline int am33_apply(struct cp12 *p)
{
 unsigned int i,j;int ret;
 if(!p->stats) return 0;
 if(!p->stats_saved_valid || !p->stats_words || p->stats_iova!=AM33_STATS_IOVA || p->vf_attempted ||
    cp12_read(p,RAW_OUTER,0x10) || cp12_read(p,RAW_INNER,0x10)) return -EPERM;
 if(am33_validate(p->stats_words)) return -E2BIG;
 for(i=0;i<AM33_STATS_DMAS;i++) {
  const u32 *w=p->stats_words+i*AM33_STATS_WORDS;
  u16 b=am33_dma_base[i],fbc=am33_fbc_ctl1[i];
  p->stats_attempted=i+1;
  /* FBC off: no writer waits on a software read count. */
  ret=cp12_write(p,RAW_OUTER,fbc,p->stats_saved[i][AM33_SAVE_WORDS-1]&~CP12_FBC_ENABLE);
  if(!ret && (cp12_read(p,RAW_OUTER,fbc)&CP12_FBC_ENABLE)) ret=-EIO;
  if(am33_extent(w)+AM33_STATS_CANARY>cp12_stats_end(p,i)-cp12_stats_off(p,i)) ret=ret ?: -E2BIG;
  ret=ret ?: am31_checked(p,RAW_OUTER,b+0x00,lower_32_bits(p->stats_iova)+cp12_stats_off(p,i));
  ret=ret ?: am31_checked(p,RAW_OUTER,b+0x04,0);
  ret=ret ?: am31_checked(p,RAW_OUTER,b+0x08,0);
  ret=ret ?: am31_checked(p,RAW_OUTER,b+0x0c,0);
  for(j=0;!ret && j<AM33_STATS_WORDS;j++) ret=am31_checked(p,RAW_OUTER,b+0x10+j*4,w[j]);
  if(!ret && am33_err_workaround[i]) {
   ret=cp12_write(p,RAW_OUTER,b+0x34,0xfffe0000);
   pr_info("cp12 am33 %s err_ctl written=fffe0000 read=%08x result=%d\n",am33_dma_name[i],cp12_read(p,RAW_OUTER,b+0x34),ret);
  }
  if(ret) {pr_info("cp12 am33 stats refusal dma=%s result=%d\n",am33_dma_name[i],ret);return ret;}
 }
 pr_info("cp12 am33 stats programmed dmas=%u iova=%08x slot=%x\n",AM33_STATS_DMAS,lower_32_bits(p->stats_iova),AM33_STATS_SLOT);
 if(p->lsci) {
  static const u32 geometry[AM35_LSCI_WORDS-1]={0,0,0,0x7ff,0xf,0x800,0};
  if(!p->lsci_saved_valid || (cp12_read(p,RAW_OUTER,0x14)|cp12_read(p,RAW_INNER,0x14))) return -EPERM;
  p->lsci_attempted=true;
  ret=am31_checked(p,RAW_OUTER,AM35_LSCI_BASE,lower_32_bits(p->stats_iova)+AM35_LSCI_SLOT*AM33_STATS_SLOT);
  for(j=0;!ret && j<ARRAY_SIZE(geometry);j++) ret=am31_checked(p,RAW_OUTER,AM35_LSCI_BASE+4+j*4,geometry[j]);
  pr_info("cp12 am35 V lsci programmed iova=%08x bytes=%u result=%d\n",lower_32_bits(p->stats_iova)+AM35_LSCI_SLOT*AM33_STATS_SLOT,AM35_LSCI_BYTES,ret);
  if(ret) return ret;
 }
 if(p->imgo) {
  const u32 row=cp12_imgo_row(p),stride=cp12_imgo_stride(p),nrows=cp12_imgo_rows(p);
  const u32 geometry[AM41_IMGO_SAVE-1]={0,0,0,row-1,nrows-1,stride};
  if(!p->imgo_saved_valid || p->lsci) return -EPERM;
  p->imgo_attempted=true;
  /* IMGO FBC off, like the statistics writers: no writer waits on a software read count. */
  ret=cp12_write(p,RAW_OUTER,AM41_IMGO_FBC,p->imgo_saved[AM41_IMGO_SAVE]&~CP12_FBC_ENABLE);
  if(!ret && (cp12_read(p,RAW_OUTER,AM41_IMGO_FBC)&CP12_FBC_ENABLE)) ret=-EIO;
  ret=ret ?: am31_checked(p,RAW_OUTER,AM41_IMGO_BASE,lower_32_bits(p->stats_iova)+cp12_imgo_off(p));
  for(j=0;!ret && j<ARRAY_SIZE(geometry);j++) ret=am31_checked(p,RAW_OUTER,AM41_IMGO_BASE+4+j*4,geometry[j]);
  pr_info("cp12 am41 Q imgo programmed iova=%08x row=%u stride=%u rows=%u err=%08x result=%d\n",
          lower_32_bits(p->stats_iova)+cp12_imgo_off(p),row,stride,nrows,
          cp12_read(p,RAW_OUTER,AM41_IMGO_ERR),ret);
  if(ret) return ret;
 }
 return 0;
}
/* Writers are already off in both views; base/geometry/FBC go back after. */
static inline int am33_restore(struct cp12 *p)
{
 unsigned int i,j;int ret=0,step;
 if(!p->stats_saved_valid) return 0;
 if(cp12_read(p,RAW_OUTER,0x10) || cp12_read(p,RAW_INNER,0x10)) return -EBUSY;
 if(p->lsci && (cp12_read(p,RAW_OUTER,0x14) || cp12_read(p,RAW_INNER,0x14))) return -EBUSY;
 if(p->lsci_saved_valid && p->lsci_attempted) {
  for(j=0;j<AM35_LSCI_WORDS;j++) {step=am31_checked(p,RAW_OUTER,AM35_LSCI_BASE+j*4,p->lsci_saved[j]);ret=ret ?: step;}
  pr_info("cp12 am35 V lsci restore result=%d\n",ret);
 }
 if(p->imgo_saved_valid && p->imgo_attempted) {
  pr_info("cp12 am41 Q imgo final err=%08x\n",cp12_read(p,RAW_OUTER,AM41_IMGO_ERR));
  for(j=0;j<AM41_IMGO_SAVE;j++) {step=am31_checked(p,RAW_OUTER,AM41_IMGO_BASE+j*4,p->imgo_saved[j]);ret=ret ?: step;}
  step=cp12_write(p,RAW_OUTER,AM41_IMGO_FBC,p->imgo_saved[AM41_IMGO_SAVE]);ret=ret ?: step;
  pr_info("cp12 am41 Q imgo restore result=%d\n",ret);
 }
 for(i=0;i<p->stats_attempted;i++) {
  u16 b=am33_dma_base[i],fbc=am33_fbc_ctl1[i];
  u32 ctl1=p->stats_saved[i][AM33_SAVE_WORDS-1];
  for(j=0;j<AM33_SAVE_WORDS-2;j++) {step=am31_checked(p,RAW_OUTER,b+j*4,p->stats_saved[i][j]);ret=ret ?: step;}
  if(am33_err_workaround[i]) {step=cp12_write(p,RAW_OUTER,b+0x34,p->stats_saved[i][AM33_SAVE_WORDS-2]);ret=ret ?: step;}
  step=cp12_write(p,RAW_OUTER,fbc,ctl1);
  if(!step && (cp12_read(p,RAW_OUTER,fbc)&CP12_FBC_ENABLE)!=(ctl1&CP12_FBC_ENABLE)) step=-EIO;
  ret=ret ?: step;
 }
 pr_info("cp12 am33 stats restore dmas=%u result=%d\n",p->stats_attempted,ret);
 if(!ret) {p->stats_saved_valid=false;p->stats_attempted=0;p->lsci_saved_valid=false;p->lsci_attempted=false;p->imgo_saved_valid=false;p->imgo_attempted=false;}
 return ret;
}
static inline int am31_save(struct cp12 *p)
{
 unsigned int i;
 if(!p->full_image) return 0;
 if(!p->armed || !cp12_healthy(p) || !cp12_tg_off(p)) return -EPERM;
 for(i=0;i<ARRAY_SIZE(am31_dest);i++) p->image_saved[i]=cp12_read(p,am31_dest[i].bank,am31_dest[i].off);
 if(p->stats) am33_save(p);
 if(p->am40z) {
  for(i=0;i<AM40_Z_WORDS;i++) p->z_saved[i]=cp12_read(p,RAW_OUTER,am40_z_off[i]);
  p->z_saved_valid=true;
 }
 p->image_saved_valid=true;return 0;
}
/* Am35 V: stock's LSC_R1 and LSCI_R1 enables on top of the image's MOD3/MOD6. */
static inline u32 am35_image_word(const struct cp12 *p, unsigned int i)
{
 u32 v=p->image_words[i];
 if(p->lsci && am31_dest[i].bank==RAW_OUTER && am31_dest[i].off==0x08) v|=AM35_LSC_EN;
 if(p->ltm && am31_dest[i].bank==RAW_OUTER && am31_dest[i].off==0x08) v|=AM36_LTM_EN;
 if (p->imgo_sel && am31_dest[i].bank == RAW_OUTER && am31_dest[i].off == AM42_SEL2)
  v = (v & ~AM42_IMGO_MASK) | (p->imgo_sel << AM42_IMGO_SHIFT);
 if(p->imgo && am31_dest[i].bank==RAW_OUTER && am31_dest[i].off==0x10) v|=AM41_IMGO_EN;
 if(p->lsci && am31_dest[i].bank==RAW_OUTER && am31_dest[i].off==0x14) v|=AM35_LSCI_EN;
 /* Am48: one-variable bisect of the MOD3 processing enables. */
 if(p->mod3_disable && am31_dest[i].bank==RAW_OUTER && am31_dest[i].off==AM48_MOD3_OFF)
  v&=~p->mod3_disable;
 return v;
}
/* Am36 W: diagnostic only - does the CQ-loaded table show in each view? */
static inline void am36_table_check(struct cp12 *p,const char *when)
{
 unsigned int w,outer=0,inner=0;
 if(!p->ltm || !p->cq_table) return;
 for(w=0;w<AM36_TABLE_WORDS;w++) {
  outer+=cp12_read(p,RAW_OUTER,0x6000+4*w)!=p->cq_table[w];
  inner+=cp12_read(p,RAW_INNER,0x6000+4*w)!=p->cq_table[w];
 }
 pr_info("cp12 am36 W table %s outer_mismatch=%u inner_mismatch=%u of %u\n",when,outer,inner,AM36_TABLE_WORDS);
}
static inline int am31_apply(struct cp12 *p)
{
 unsigned int i;int ret;
 u32 fmt = 0;
 if(!p->full_image) return 0;
 if(!p->image_saved_valid || !p->image_words || !p->cq_done || p->cq_inflight || p->vf_attempted || !cp12_healthy(p)) return -EPERM;
 /* Writer base/geometry first: the image sets MOD5 last, with the enables. */
 am36_table_check(p,"after-cq");
 if(p->per_frame_cq) pr_info("cp12 am38 X CQ done frame=0 load=0 inner_ltm=%u\n",
  !!(cp12_read(p,RAW_INNER,0x08)&AM36_LTM_EN));
 ret=am33_apply(p);
 if(ret) return ret;
 for(i=0;i<ARRAY_SIZE(am31_dest);i++) {
  p->image_attempted=i+1;
  ret=am31_checked(p,am31_dest[i].bank,am31_dest[i].off,am35_image_word(p,i));
  if(ret) {pr_info("cp12 am31 image refusal index=%u result=%d\n",i,ret);return ret;}
 }
 p->image_applied=true;
 if (p->imgo_wfbc) {
  /* Admit only the measured zero baseline. Restore it on every exit. */
  if (cp12_read(p, RAW_OUTER, CP12_WFBC_EN) ||
      cp12_read(p, RAW_INNER, CP12_WFBC_EN))
   return -EBUSY;
  p->imgo_wfbc_touched = true;
  ret = am31_checked(p, RAW_OUTER, CP12_WFBC_EN, BIT(0));
  if (ret)
   return ret;
 }
 if(p->am40z) {
  /* Am40 Z: write the stock values; a word that won't take the write is status (logged, not refused). */
  if(!p->z_saved_valid || !p->z_words) return -EPERM;
  for(i=0;i<AM40_Z_WORDS;i++) {
   p->z_attempted=i+1;
   ret=cp12_write(p,RAW_OUTER,am40_z_off[i],p->z_words[i]);
   if(ret) return ret;
   pr_info("cp12 am40 Z word off=%04x saved=%08x written=%08x read=%08x took=%u\n",am40_z_off[i],p->z_saved[i],
           p->z_words[i],cp12_read(p,RAW_OUTER,am40_z_off[i]),cp12_read(p,RAW_OUTER,am40_z_off[i])==p->z_words[i]);
  }
 }
 if (p->am54) {
  fmt = cp12_read(p, RAW_OUTER, AM54_FMT5_SEL);
  /* The inner view latches from the outer view. Both must be restorable. */
  if (cp12_read(p, RAW_INNER, AM54_FMT5_SEL) != fmt ||
      (fmt & AM54_IMGO_FMT_MASK)) {
   pr_err("cp12 am54 format baseline refused before_vf=1\n");
   return -EIO;
  }
  if (p->imgo_fmt) {
   p->am54_fmt_saved = fmt;
   p->am54_fmt_touched = true;
   fmt = (fmt & ~AM54_IMGO_FMT_MASK) | p->imgo_fmt;
   ret = am31_checked(p, RAW_OUTER, AM54_FMT5_SEL, fmt);
   if (ret)
    return ret;
  }
 }
 ret=cp12_latch(p);
 if (p->am54 && !ret) {
  u32 outer = cp12_read(p, RAW_OUTER, AM54_FMT5_SEL);
  u32 inner = cp12_read(p, RAW_INNER, AM54_FMT5_SEL);

  if (outer != fmt || inner != fmt)
   ret = -EIO;
  pr_info("cp12 am54 format field_scan=%u outer=%08x inner=%08x before_vf=1 result=%d\n",
          p->imgo_fmt, outer, inner, ret);
 }
 if (!ret && p->imgo_sel) {
  u32 outer = (cp12_read(p, RAW_OUTER, AM42_SEL2) & AM42_IMGO_MASK) >> AM42_IMGO_SHIFT;
  u32 inner = (cp12_read(p, RAW_INNER, AM42_SEL2) & AM42_IMGO_MASK) >> AM42_IMGO_SHIFT;

  pr_info("cp12 am42 selector=%u outer=%u inner=%u before_vf=%u\n",
          p->imgo_sel, outer, inner, !p->vf_attempted);
  if (outer != p->imgo_sel || inner != p->imgo_sel)
   ret = -EIO;
 }
 if(!ret && p->am40z)
  for(i=0;i<AM40_Z_WORDS;i++)
   pr_info("cp12 am40 Z latched off=%04x outer=%08x inner=%08x\n",am40_z_off[i],
           cp12_read(p,RAW_OUTER,am40_z_off[i]),cp12_read(p,RAW_INNER,am40_z_off[i]));
 if(!ret && (cp12_read(p,RAW_OUTER,0x10)!=(p->stats ? AM33_MOD5_STOCK|(p->imgo ? AM41_IMGO_EN : 0) : 0) ||
    cp12_read(p,RAW_INNER,0x10)!=(p->stats ? AM33_MOD5_STOCK|(p->imgo ? AM41_IMGO_EN : 0) : 0) ||
    cp12_read(p,RAW_OUTER,0x14)!=(p->lsci ? AM35_LSCI_EN : 0) || cp12_read(p,RAW_INNER,0x14)!=(p->lsci ? AM35_LSCI_EN : 0) ||
    (p->lsci && (!(cp12_read(p,RAW_OUTER,0x08)&AM35_LSC_EN) || !(cp12_read(p,RAW_INNER,0x08)&AM35_LSC_EN))) ||
    (p->ltm && (!(cp12_read(p,RAW_OUTER,0x08)&AM36_LTM_EN) || !(cp12_read(p,RAW_INNER,0x08)&AM36_LTM_EN))) ||
    cp12_read(p,YUV_OUTER,0x10)!=CP12_YUV_WRITERS || cp12_read(p,YUV_INNER,0x10)!=CP12_YUV_WRITERS ||
    cp12_read(p,YUV_OUTER,0x14) || cp12_read(p,YUV_INNER,0x14))) ret=-EPERM;
 if (p->mod3_disable)
  pr_info("cp12 am48 mod3 disable=%08x outer=%08x inner=%08x before_vf=%u\n",
          p->mod3_disable, cp12_read(p, RAW_OUTER, AM48_MOD3_OFF),
          cp12_read(p, RAW_INNER, AM48_MOD3_OFF), !p->vf_attempted);
 am36_table_check(p,"after-image");
 ret=ret ?: am38_frame_blob(p);
 pr_info("cp12 am31 image applied words=%u result=%d before_vf=%u\n",(unsigned int)ARRAY_SIZE(am31_dest),ret,!p->vf_attempted);
 return ret;
}
static inline int am31_restore(struct cp12 *p)
{
 unsigned int i;int ret=0,step;
 if(!p->image_saved_valid) return 0;
 if(p->cq_inflight || !cp12_tg_off(p) || !cp12_no_ostd(p)) return -EBUSY;
 if (p->imgo_wfbc_touched)
  ret = am31_checked(p, RAW_OUTER, CP12_WFBC_EN, 0);
 /* All touched config words, including a failed apply, are restored. */
 for(i=0;i<p->image_attempted;i++) {
  step=am31_checked(p,am31_dest[i].bank,am31_dest[i].off,p->image_saved[i]);ret=ret ?: step;
 }
 if(p->z_saved_valid) {
  /* Status words may not read back the saved value; only a refused write fails the restore. */
  for(i=0;i<p->z_attempted;i++) {
   step=cp12_write(p,RAW_OUTER,am40_z_off[i],p->z_saved[i]);ret=ret ?: step;
   pr_info("cp12 am40 Z restore off=%04x saved=%08x read=%08x\n",am40_z_off[i],p->z_saved[i],cp12_read(p,RAW_OUTER,am40_z_off[i]));
  }
  if(!ret) {p->z_saved_valid=false;p->z_attempted=0;}
 }
 if (p->am54_fmt_touched) {
  step = am31_checked(p, RAW_OUTER, AM54_FMT5_SEL, p->am54_fmt_saved);
  ret = ret ?: step;
 }
 ret=cp12_latch(p) ?: ret;
 if(p->stats_saved_valid) {
  step=ret ? ret : am33_restore(p);
  ret=ret ?: step;
  ret=cp12_latch(p) ?: ret;
 }
 if (p->am54_fmt_touched) {
  u32 outer = cp12_read(p, RAW_OUTER, AM54_FMT5_SEL);
  u32 inner = cp12_read(p, RAW_INNER, AM54_FMT5_SEL);

  if (outer != p->am54_fmt_saved || inner != p->am54_fmt_saved)
   ret = ret ?: -EIO;
  pr_info("cp12 am54 format restore outer=%08x inner=%08x result=%d\n",
          outer, inner, ret);
  if (!ret)
   p->am54_fmt_touched = false;
 }
 if (p->imgo_wfbc_touched) {
  u32 outer = cp12_read(p, RAW_OUTER, CP12_WFBC_EN);
  u32 inner = cp12_read(p, RAW_INNER, CP12_WFBC_EN);
  if (outer || inner)
   ret = ret ?: -EIO;
  pr_info("cp12 am46 restore outer=%08x inner=%08x result=%d\n", outer, inner, ret);
  if (!ret)
   p->imgo_wfbc_touched = false;
 }
 pr_info("cp12 am31 image restore words=%u result=%d\n",p->image_attempted,ret);
 if(!ret) {p->image_saved_valid=false;p->image_applied=false;}
 return ret;
}

#include "am27-core.h"

static inline int cp12_stop(struct cp12 *p)
{
	static const struct cp12_reg raw_off[] = { { 0, 0 }, { 4, 0 }, { 8, 0 } };
	static const struct cp12_reg yuv_off[] = { { 0, 0 }, { 8, 0 }, { 0xc, 0 } };
	int ret = 0, step;

	if (p->vf_attempted) {
		ret = cp12_modify(p, RAW_OUTER, CP12_TG_VF, BIT(0), 0);
		step = cp12_tg_latch(p);
		ret = ret ?: step;
	}
	if (p->cmos_attempted) {
		unsigned int samples;

		for (samples = 0; samples < 100; samples++) {
			if ((cp12_read(p, RAW_OUTER, CP12_TG_STATE) & CP12_TG_IDLE_MASK) == CP12_TG_IDLE)
				break;
			p->ops->pause(p);
		}
		if (samples == 100)
			ret = ret ?: -ETIMEDOUT;
		/* Am6: extra frames are a result, not an unclean stop (poll reports -EOVERFLOW). */
		if (p->vf_attempted)
			p->frames = max(p->frames, cp12_frames(p));
		step = cp12_modify(p, RAW_OUTER, CP12_TG_CMOS, BIT(0), 0);
		ret = ret ?: step;
	}
	if (p->sensor_attempted) {
		step = p->ops->sensor(p, false);
		ret = ret ?: step;
	}
	if (p->route_attempted) {
		step = p->ops->route(p, false);
		ret = ret ?: step;
	}
	if (p->programmed) {
		step = cp12_write(p, YUV_OUTER, 0x10, 0);
		ret = ret ?: step;
		/* Am33 S: the statistics writers stop with the YUV writers. */
		if (p->stats && p->image_attempted) {
			step = cp12_write(p, RAW_OUTER, 0x10, 0);
			ret = ret ?: step;
			if (p->lsci) {
				step = cp12_write(p, RAW_OUTER, 0x14, 0);
				ret = ret ?: step;
			}
		}
		step = cp12_latch(p);
		ret = ret ?: step;
	}
	step = cp12_quiet(p, p->cmos_attempted);
	ret = ret ?: step;
	step = am29_irq_off(p);
	ret = ret ?: step;
	step = am23_cq_restore(p);
 ret = ret ?: step;
 step = am22_tg_restore(p);
 ret = ret ?: step;
 step = am21_restore(p);
 ret = ret ?: step;
 step = am20_selector_restore(p);
	ret = ret ?: step;
	/* Am13: shared camsys-main HALT words and start-up state go back on every path. */
	step = cp12_startup_restore(p);
	ret = ret ?: step;
	if (ret || !p->programmed)
		return ret;
	/* Once the writers have drained, disable the inline stages in both views. */
	ret = cp12_program(p, YUV_OUTER, yuv_off, ARRAY_SIZE(yuv_off));
	ret = ret ?: cp12_write(p, RMS_OUTER, 0, 0);
	ret = ret ?: cp12_program(p, RAW_OUTER, raw_off, ARRAY_SIZE(raw_off));
	ret = ret ?: cp12_latch(p);
	if (!ret && p->replay_snapshot)
		ret = am16_restore(p);
	if (ret || cp12_read(p, RAW_INNER, 0) || cp12_read(p, RMS_INNER, 0) ||
	    cp12_read(p, YUV_INNER, 8) || cp12_read(p, YUV_INNER, 0xc))
		return ret ?: -EIO;
	return 0;
}

#define CP12_PAIR(lo, hi, mask) (((lo) & (mask)) | (((hi) & (mask)) << 16))
#define CP12_UNITY 0x200U

static inline int cp12_pipeline(struct cp12 *p)
{
	const bool preview = p->stock_geometry || p->stock_input;
	const u32 width = preview ? GC16B3C_PREVIEW_WIDTH : CP12_SRC_WIDTH;
	const u32 height = preview ? GC16B3C_PREVIEW_HEIGHT : CP12_SRC_HEIGHT;
	/* Stock CQ programs 0x128 at SEP_R1/CRP_R5, while TG uses 2320 / 8. */
	const u32 crop_first = preview ? 0x128 : CP12_SRC_WIDTH / 8;
	static const struct cp12_reg fbc[] = {
		{ 0x03b0, CP12_YUV_WRITERS }, { 0x03b4, CP12_YUV_WRITERS },
		{ 0x0310, 0 }, { 0x00a0, CP12_YUV_WRITERS }, { 0x0100, 0 },
	};
	const struct cp12_reg raw[] = {
		{ 0x0000, 3 }, { 0x0004, 1 }, { 0x0008, BIT(3) | BIT(5) },
		{ 0x000c, 0 }, { 0x0010, 0 }, { 0x0014, 0 }, { 0x0064, 0 },
		/* Am8: SEL2 (reset 0x205: IMG_SEL=2, CRP_R1_SEL=1, FLK_SEL=1) and FMT5 to stock zero. */
		{ 0x0068, 0 }, { 0x0080, 0 },
		/* Am10: stock sub-CQ words: DCIF_CTL.DCIF_EN, SFT_CTL BCV_R1/R5 shift 6. */
		{ 0x00e0, 1 }, { 0x00f0, 0x6006 },
		/* Am11: SW_SUB_CTL.SUB_EN reset value 1 made RAW A a multi-RAW sub; stock and GPL reset write 0. */
		{ 0x00cc, 0 },
		{ 0x0070, 0x10f }, { 0x0074, 0x00a005bf }, { 0x0078, 0x280 },
		{ 0x0084, 0x400 }, { 0x0088, 0xa2a80 }, { 0x0090, 0x10000 },
		{ 0x0708, CP12_TG_GRAB(p, width) }, { 0x070c, height << 16 },
		{ 0x07c0, crop_first }, { 0x07c4, CP12_WINDOW(width) },
		{ 0x07c8, height },
		/* Neutral ten-bit OBC: zero offsets and full-scale upper clamps. */
		{ 0x1024, BIT(4) }, { 0x1028, GENMASK(21, 12) },
		{ 0x102c, GENMASK(21, 12) }, { 0x1030, GENMASK(21, 12) }, { 0x1034, GENMASK(21, 12) },
		{ 0x1038, CP12_PAIR(10, 10, 0xf) }, { 0x103c, CP12_PAIR(10, 10, 0xf) },
		{ 0x1040, CP12_UNITY },
		{ 0x1048, CP12_PAIR(CP12_UNITY, CP12_UNITY, 0x1fff) }, { 0x104c, CP12_UNITY },
		{ 0x1050, CP12_PAIR(CP12_UNITY, CP12_UNITY, 0x1fff) }, { 0x1054, CP12_UNITY },
		{ 0x1058, CP12_PAIR(CP12_UNITY, CP12_UNITY, 0x1fff) },
		{ 0x105c, CP12_PAIR(CP12_UNITY, CP12_UNITY, 0x1fff) },
		{ 0x1060, 0xf }, { 0x1064, CP12_WINDOW(width) }, { 0x1068, CP12_WINDOW(height) },
	};
	const struct cp12_reg rms[] = {
		{ 0x0000, 0x41 }, { 0x0004, 0 }, { 0x0008, 0 }, { 0x0080, 0 }, { 0x0084, 0x400 },
		{ 0x00f0, 0x662 }, { 0x00f4, 4 },
		{ 0x05c0, crop_first }, { 0x05c4, CP12_WINDOW(width) },
		{ 0x05c8, height }, { 0x0400, CP12_WINDOW(width / 4) },
		{ 0x0404, CP12_WINDOW(height) }, { 0x0408, 0 },
	};
	const struct cp12_reg top[] = {
		{ 0, 1 }, { 4, 0 }, { 8, 0x605f }, { 0xc, 0x4303 },
		{ 0x10, p->replay ? 0 : CP12_YUV_WRITERS }, { 0x14, 0 }, { 0x64, 0x1000 }, { 0x70, 3 }, { 0x78, 3 },
		/* Am10: stock PIX2TO1_CTL manual enables. */
		{ 0x3d0, 0x1fff },
	};
	const struct cp12_reg tables[] = {
		/* CCM row pairs with unity diagonal and inferred unclipped 12-bit range. */
		{ 0x2000, CP12_UNITY }, { 0x2004, 0 }, { 0x2008, CP12_UNITY << 16 },
		{ 0x200c, 0 }, { 0x2010, 0 }, { 0x2014, CP12_UNITY },
		{ 0x2018, 0 }, { 0x201c, 0xfff << 16 }, { 0x2020, 0 },
		/* Linear gamma over ten-bit samples, all channels, full range. */
		{ 0x2480, (0xf << 16) | (2 * ((1 << 10) - 1)) },
		/* Full-range BT.601 coefficients in signed Q9 rows. */
		{ 0x24c0, CP12_PAIR(153, 301, 0x7ff) }, { 0x24c4, 58 },
		{ 0x24c8, CP12_PAIR(-86, -170, 0x7ff) }, { 0x24cc, 256 },
		{ 0x24d0, CP12_PAIR(256, -214, 0x7ff) }, { 0x24d4, -42 & 0x7ff },
		{ 0x2500, 0 }, { 0x2504, 0xf }, { 0x2508, CP12_WINDOW(width) },
		{ 0x250c, CP12_WINDOW(height) }, { 0x3380, CP12_DIM(height, width) },
		/* Preview uses stock am22 frame-1 crop, phases and scaler steps. */
		{ 0x2540, preview ? 0x0a0a0000 : 0x0f0f0000 },
		{ 0x2544, CP12_DIM(width, height) },
		{ 0x2548, CP12_DIM(CP12_NV21_WIDTH, CP12_NV21_HEIGHT) },
		{ 0x254c, preview ? 0xabd2 : ((width << 15) + CP12_NV21_WIDTH / 2) / CP12_NV21_WIDTH },
		{ 0x2550, preview ? 0xabc5 : ((height << 15) + CP12_NV21_HEIGHT / 2) / CP12_NV21_HEIGHT },
		{ 0x2554, preview ? 0xc1 : 0 }, { 0x2558, preview ? 0x1749 : 0 },
		{ 0x255c, preview ? 0x92 : 0 }, { 0x2560, preview ? 0x1692 : 0 },
		{ 0x2740, 0x00020007 }, { 0x2744, CP12_DIM(width, height) },
		{ 0x2748, CP12_DIM(CP12_NV21_WIDTH, CP12_NV21_HEIGHT) },
		{ 0x274c, preview ? 0x47 : 0 }, { 0x2750, preview ? 0xf3b71 : 0 },
		{ 0x2754, preview ? 0x36 : 0 }, { 0x2758, preview ? 0x86894 : 0 }, { 0x275c, 0 },
		{ 0x2760, 0 }, { 0x2780, 0 }, { 0x2784, 0 },
		{ 0x2788, preview ? 0xbeb57 : (CP12_NV21_WIDTH << 20) / width },
		{ 0x278c, preview ? 0xbec41 : (CP12_NV21_HEIGHT << 20) / height },
		{ 0x2ac0, (16 << 16) | CP12_NV21_HEIGHT }, { 0x2ac4, CP12_WINDOW(CP12_NV21_WIDTH) },
		{ 0x2ac8, 0xffff0000 }, { 0x2acc, 0x40 },
		{ 0x2b00, (16 << 16) | (CP12_NV21_HEIGHT / 2) }, { 0x2b04, CP12_WINDOW(CP12_NV21_WIDTH) },
		{ 0x2b08, 0xffff0000 }, { 0x2b0c, 0x40 },
		{ 0x3000, CP12_WINDOW(CP12_NV21_WIDTH) }, { 0x3004, CP12_WINDOW(CP12_NV21_HEIGHT) },
		{ 0x3008, 0 }, { 0x3040, CP12_WINDOW(CP12_NV21_WIDTH) },
		{ 0x3044, CP12_WINDOW(CP12_NV21_HEIGHT) }, { 0x3048, 1 },
		{ 0x3200, 0xc0000 }, { 0x3240, 0xc0001 },
	};
	static const struct { u16 off, words; } dm_bursts[] = {
		{ 0x0400, 16 }, { 0x0444, 6 }, { 0x0460, 3 }, { 0x0474, 15 },
	};
	unsigned int burst, j, dm = 0;
	int ret;

	if (p->replay || p->cq_path)
		am16_save(p);
	p->programmed = true;
	ret = p->replay ? 0 : cp12_program(p, YUV_OUTER, fbc, ARRAY_SIZE(fbc));
	ret = ret ?: cp12_program(p, RAW_OUTER, raw, ARRAY_SIZE(raw));
	ret = ret ?: cp12_program(p, RMS_OUTER, rms, ARRAY_SIZE(rms));
	ret = ret ?: cp12_program(p, YUV_OUTER, top, ARRAY_SIZE(top));
	if (ret)
		return ret;
	for (burst = 0; burst < ARRAY_SIZE(dm_bursts); burst++) {
		for (j = 0; j < dm_bursts[burst].words; j++) {
			u16 off = dm_bursts[burst].off + j * 4;
			u32 word = off == 0x04ac ? CP12_DIM(width, height) : p->dm[dm];

			ret = cp12_write(p, YUV_OUTER, off, word);
			if (ret)
				return ret;
			dm++;
		}
	}
	for (j = 0; j < 256; j++) {
		ret = cp12_write(p, YUV_OUTER, 0x2080 + j * 4, j << 2);
		if (ret)
			return ret;
	}
	ret = cp12_program(p, YUV_OUTER, tables, ARRAY_SIZE(tables));
	if (!ret && p->replay) {
		/* The owner lease protects setup. VF, FBC and both DMA writers are still off. */
		ret = am16_apply(p);
		if (!ret && (cp12_admit(p) || !cp12_no_ostd(p) || !cp12_healthy(p)))
			ret = -EIO;
		if (!ret) {
			ret = am16_verify(p, p->replay, true);
			if (ret)
				p->replay_partial = !cp12_admit(p) && cp12_no_ostd(p) &&
						    cp12_healthy(p);
		}
	}
	ret = ret ?: cp12_dma_program(p, cp12_dma_write_reg, p->iova, cp12_stock_dma);
	if (!ret && p->replay) {
		ret = cp12_program(p, YUV_OUTER, fbc, ARRAY_SIZE(fbc));
		ret = ret ?: cp12_write(p, YUV_OUTER, 0x10, CP12_YUV_WRITERS);
	}
	ret = ret ?: cp12_startup_apply(p);
 ret = ret ?: am21_apply(p);
	ret = ret ?: cp12_write(p, RAW_OUTER, 0x60, 0x8014);
	/* F relocates only the initial DB_EN toggle; retain the early force-load. */
	ret = ret ?: (p->late_toggle ? cp12_modify(p, RAW_OUTER, 0x60, BIT(5), BIT(5)) : cp12_latch(p));
	return ret ?: cp12_latch_gate(p);
}

static inline int cp12_frame(struct cp12 *p)
{
	const bool preview = p->stock_geometry || p->stock_input;
	const u32 width = preview ? GC16B3C_PREVIEW_WIDTH : CP12_SRC_WIDTH;
	const u32 height = preview ? GC16B3C_PREVIEW_HEIGHT : CP12_SRC_HEIGHT;
	int ret;

	if (!cp12_healthy(p) || !cp12_tg_off(p))
		return -EIO;
	p->route_attempted = true;
	ret = p->ops->route(p, true);
	if (ret)
		return ret;
	p->sensor_attempted = true;
	ret = p->ops->sensor(p, true);
	if (ret)
		return ret;
	if (p->late_toggle) {
		ret = am20_toggle(p);
		if (ret)
			return ret;
	}
	if (cp12_read(p, RAW_OUTER, 0x0708) != CP12_TG_GRAB(p, width) ||
	    cp12_read(p, RAW_OUTER, 0x070c) != height << 16)
		return -EIO;
	ret = cp12_write(p, RAW_OUTER, 0x2c40, 1);
	if (ret)
		return ret;
	ret = cp12_topdebug_arm(p);
	if (ret)
		return ret;
	p->cmos_attempted = true;
	ret = p->tg_bus8 ? am22_tg_enable(p) :
  cp12_modify(p, RAW_OUTER, CP12_TG_CMOS, BIT(0), BIT(0));
	ret = ret ?: cp12_tg_latch(p);
 ret = ret ?: am23_cq_run(p);
 ret = ret ?: am31_apply(p);
	ret = ret ?: cp12_latch_gate(p);
	if (!ret && p->replay)
		ret = am16_verify(p, p->replay, false);
	if (!ret && (p->replay || p->stock_geometry)) {
		/* No writers or memory readers beyond the two guarded YUV planes. */
		if (cp12_read(p, RAW_OUTER, 0x10) || cp12_read(p, RAW_INNER, 0x10) ||
		    cp12_read(p, RAW_OUTER, 0x14) || cp12_read(p, RAW_INNER, 0x14) ||
		    cp12_read(p, YUV_INNER, CP12_UV_BASE) !=
			    lower_32_bits(p->iova) + CP12_NV21_UV_OFFSET)
			ret = -EIO;
	}
	cp12_tg_log(p, "cmos");
	/* Am4: the inner TG view loads at the next frame boundary (CP9 checked outer only). */
	if (ret || !(cp12_read(p, RAW_OUTER, CP12_TG_CMOS) & BIT(0)))
		return ret ?: -EIO;
	if (p->fbc_probe) {
		cp12_topdebug_dump(p, "pre-vf");
		cp12_fbc_sample(p, "pre-vf");
	}
	if (p->tg_probe) {
		ret = am20_capture(p); /* before-VF baseline */
		if (ret)
			return ret;
	}
	if(p->per_frame_cq) {
		if(!p->ops->sof_start || !p->ops->sof_stop || !p->ops->sof_result ||
		   !p->ops->cq_irq_status || !p->ops->raw_irq_status) return -EOPNOTSUPP;
		ret=p->ops->sof_start(p);if(ret) return ret;
	}
	/* The status registers are read-clear with INT_EN cleared. */
	if (!p->am21) {
  cp12_read(p, RAW_OUTER, CP12_RAW_INT);
  cp12_read(p, YUV_OUTER, CP12_YUV_INT);
 }
 if (p->imgo_wfbc) {
  u32 enable = cp12_read(p, RAW_OUTER, CP12_WFBC_EN);
  u32 inner = cp12_read(p, RAW_INNER, CP12_WFBC_EN);
  if (!p->imgo_wfbc_touched || enable != BIT(0) || !cp12_healthy(p))
   return -EIO;
  ret = cp12_write(p, RAW_OUTER, CP12_WFBC_INC, enable);
  pr_info("cp12 am46 enqueue mask=%08x inner_en=%08x before_vf=1 result=%d\n",
          enable, inner, ret);
  if (ret)
   return ret;
 }
	p->tg_before = cp12_read(p, RAW_OUTER, CP12_TG_STATE);
 if (p->q2_trace) {
  p->q2_start = p->ops->now(p);
  if (p->imgo_debug) {
   ret = am47_sample(p, 0, 0, am47_blocked(p));
   if (ret)
    return ret;
   /* The pre-VF sweep ends before the VF-relative poll timer starts. */
   p->q2_start = p->ops->now(p);
  }
  am43_sample_due(p);
 }
	p->vf_attempted = true;
	if (p->rawi) {
		/* Am49: no TG and no VF; one RAWI_R5 trigger starts the RAW engine. */
		ret = am49_start(p);
		if (ret)
			return ret;
		am49_log(p, "triggered");
		ret = cp12_poll_frame(p);
		am49_log(p, "poll-end");
		am49_log_fmt(p, "poll-end");
		if (p->imgo_debug)
			am47_report(p);
		return ret;
	}
	if (p->yuv_credit) {
		/* Vendor stream-on order: toggle_db(), rwfbc_inc_setup(), then VF. */
		ret = cp12_modify(p, RAW_OUTER, 0x60, BIT(4), 0);
		(void)cp12_read(p, RAW_OUTER, 0x60);
		ret = ret ?: cp12_modify(p, RAW_OUTER, 0x60, BIT(4), BIT(4));
		ret = ret ?: am58_credit(p);
		p->am58_last_frames = p->frames;
		pr_info("cp12 am58 pre-vf db_toggle+credit mode=%u misc=%08x wfbc_en=%08x result=%d\n",
			p->yuv_credit, cp12_read(p, RAW_OUTER, 0x60), cp12_read(p, YUV_OUTER, CP12_WFBC_EN), ret);
		if (ret)
			return ret;
	}
	ret = cp12_modify(p, RAW_OUTER, CP12_TG_VF, BIT(0), BIT(0));
	cp12_tg_log(p, "vf");
	if (ret || !(cp12_read(p, RAW_OUTER, CP12_TG_VF) & BIT(0)))
		return ret ?: -EIO;
	ret = cp12_poll_frame(p);
 if(p->per_frame_cq) {
  int stop=am29_irq_off(p);
  ret=ret ?: stop;
 }
	if (p->larb_capture && p->stock_reset && p->power_verified && cp12_healthy(p)) {
		unsigned int i;

		for (i = 0; i < ARRAY_SIZE(cp12_larb_capture_offsets); i++) {
			u16 off = cp12_larb_capture_offsets[i];
			u32 larb16 = cp12_read(p, LARB16, off);
			u32 larb17 = cp12_read(p, LARB17, off);

			pr_info("cp12 am45 larb off=%03x l16=%08x l17=%08x\n",
				off, larb16, larb17);
		}
	}
 if(p->snapshot_requested && ret && !p->cq_inflight && cp12_healthy(p)) {
  int snapshot_ret=p->ops->bank_snapshot(p);
  pr_info("cp12 am31 snapshot result=%d\n",snapshot_ret);
  ret=snapshot_ret ?: ret;
 }
	if (p->tg_probe) {
		int last = am20_capture(p);

		ret = ret ?: last;
	}
	if (p->am52 && p->am52_started) {
		int closed = am52_close(p);

		ret = ret ?: closed;
	}
	if (p->imgo_debug)
		am47_report(p);
	am52_report(p);
	if (p->yuv_credit)
		pr_info("cp12 am58 credits=%u mode=%u frames=%u\n", p->am58_credits, p->yuv_credit, p->frames);
	am43_report(p);
	am20_report(p);
	cp12_tg_log(p, "poll-end");
	pr_info("cp12 poll-end raw_int=%08x yuv_int=%08x frames=%u ostd_seen=%u\n",
		p->raw_status, p->yuv_status, p->frames, p->ostd_seen);
	cp12_diagnostics(p);
	cp12_topdebug_dump(p, "end");
	if (p->fbc_probe)
		cp12_fbc_sample(p, "end");
	return ret;
}

static inline int cp12_run(struct cp12 *p)
{
	unsigned int stage;
	int ret, clean;
	bool untouched;

	p->phase = "claim";
	ret = p->ops->claim(p);
	if (ret)
		goto drop;
	for (stage = PD13; stage <= RECEIVER; stage++) {
		p->phase = "power and clocks";
		ret = p->ops->enable(p, stage);
		if (ret)
			goto drop;
		if (stage == ENGINE_CLOCKS)
			p->raw_ready = true;
	}
	p->power_verified = true;
	am15_log_handoff(p, "before-route");
	p->phase = "reset status guard";
	ret = -EHOSTDOWN;
	if (!cp12_tg_off(p) ||
	    (cp12_read(p, YUV_OUTER, 0x4068) & CP12_YUV_IDLE) != CP12_YUV_IDLE)
		goto drop;
	p->guard_passed = true;
	p->baseline[0] = cp12_read(p, YUV_OUTER, CP12_Y_BASE + CP12_DMA_ERR) & 0xffff;
	p->baseline[1] = cp12_read(p, YUV_OUTER, CP12_UV_BASE + CP12_DMA_ERR) & 0xffff;
	pr_info("cp12 baseline y=%04x uv=%04x\n", p->baseline[0], p->baseline[1]);
	ret = -EBUSY;
	if (p->baseline[0] || p->baseline[1] || cp12_admit(p) || !cp12_no_ostd(p) ||
	    cp12_read(p, RAW_OUTER, 0) || cp12_read(p, RAW_INNER, 0) ||
	    cp12_read(p, RMS_OUTER, 0) || cp12_read(p, RMS_INNER, 0) ||
	    cp12_read(p, YUV_OUTER, 8) || cp12_read(p, YUV_OUTER, 0xc) ||
	    cp12_read(p, YUV_INNER, 8) || cp12_read(p, YUV_INNER, 0xc) ||
	    cp12_read(p, RAW_OUTER, 0x4068) != 0x37ffffff ||
	    ((cp12_read(p, RAW_OUTER, 0x0410) | cp12_read(p, RAW_INNER, 0x0410) |
	      cp12_read(p, RAW_OUTER, 0x0440) | cp12_read(p, RAW_INNER, 0x0440)) & BIT(0)))
		goto drop;
	p->phase = "fill";
	ret = p->ops->fill(p);
	if (ret)
		goto drop;
	p->filled = true;
	p->phase = "map";
	ret = p->ops->map(p);
	if (ret == -EUCLEAN)
		goto pin;
	if (ret)
		goto drop;
	p->phase = "arm";
	ret = p->ops->arm(p, cp12_admit);
	if (ret)
		goto pin;
	p->armed = true;
	if (p->iova != CP12_SLOT_IOVA || !cp12_healthy(p)) {
		ret = -EIO;
		goto pin;
	}
	p->phase = "stock reset and init";
 ret=am27_reset_init(p);
 if(ret) {
  if(p->reset_uncertain) goto pin;
  clean=am27_restore(p);
  if(clean) goto pin;
  clean=p->ops->inspect(p,false);
  if(clean) goto pin;
  clean=p->ops->unmap(p);
  if(clean) goto pin;
  p->armed=false;goto release;
 }
 ret=am31_save(p);if(ret) goto pin;
 p->phase = "program and inner latch";
	ret = cp12_pipeline(p);
	if (!ret) {
		p->phase = "one frame";
		ret = cp12_frame(p);
	}
	clean=am29_irq_off(p);
	ret=ret ?: clean;
	if(p->per_frame_cq && !clean) ret=ret ?: p->ops->sof_result(p);
	if(clean) goto pin;
	am21_report(p);
 if (ret)
		cp12_diagnostics(p);
	am15_log_handoff(p, p->phase);
 /* A started but uncompleted reader may still write TG/control words.
  * Do not tear down or unmap a timed-out/faulted/uncertain CQ. */
 if(p->cq_inflight) goto pin;
	clean = cp12_stop(p);
 if (!clean && p->dbg_mux_dirty) clean = am47_restore(p);
 if (p->rawi_touched) { int r49 = am49_restore(p);
  pr_info("cp12 am49 restore result=%d\n", r49); if (r49 && clean >= 0) clean = r49; }
 if(!clean) clean=am31_restore(p);
 if(!clean) clean=am27_restore(p);
	if (p->vf_attempted && cp12_sample_errors(p))
		clean = clean ?: -EIO;
	ret = ret ?: clean;
	clean = p->ops->inspect(p, p->vf_attempted) ?: clean;
	p->filled = false;
	if (!ret && (!p->y_rows || !p->uv_rows))
		ret = -ENODATA;
	cp12_diagnostics(p);
	/*
	 * Am4/Am5: a failure after VF with no outstanding write ever seen, no written row, no fault, no DONE
	 * and no RAW error, after a clean stop and guard inspection, is provably
	 * untouched memory: release instead of pinning.
	 */
	untouched = p->vf_attempted && !p->ostd_seen && !p->y_rows && !p->uv_rows &&
		    !p->ops->faulted(p) && !(p->yuv_status & CP12_YUV_DONE) &&
		    !(p->raw_status & CP12_RAW_ERRORS);
	if (ret && untouched && !clean)
		pr_info("cp12 untouched failure ret=%d: releasing without pin\n", ret);
	if (clean || (ret && p->vf_attempted && !untouched)) {
		ret = ret ?: clean;
		goto pin;
	}
	clean = p->ops->unmap(p);
	if (clean) {
		ret = ret ?: clean;
		goto pin;
	}
	p->armed = false;
	goto release;

drop:
	cp12_diagnostics(p);
	if (p->filled) {
		clean = p->ops->inspect(p, false);
		p->filled = false;
		if (clean) {
			ret = ret ?: clean;
			goto pin;
		}
	}
release:
	clean = p->ops->drop(p);
	return ret ?: clean;

pin:
 am29_irq_off(p);
	if (p->filled)
		p->ops->inspect(p, p->vf_attempted);
	cp12_diagnostics(p);
	p->pinned = true;
	return ret;
}

#endif
