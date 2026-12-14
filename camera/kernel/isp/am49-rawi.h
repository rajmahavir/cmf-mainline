/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Am49: feed RAW A from memory through RAWI_R5, the channel the vendor M2M path
 * uses (mtk_cam-job.c trigger_m2m() -> trigger_rawi_r5()). Its IOMMU port is
 * rawi_r5 = LARB16 port 4, which the 104e statistics lease already translates,
 * so this needs no kernel change. The source strip lives past the IMGO extent
 * inside the same mapped statistics window.
 */
static inline u32 am49_src_iova(const struct cp12 *p)
{
	return lower_32_bits(p->stats_iova) + AM49_SRC_OFF;
}

/* Read the raw channel's own line counters; no mux, no write. */
static inline void am49_log(struct cp12 *p, const char *when)
{
	u32 lc = cp12_read(p, RAW_OUTER, AM49_RAWI_LINE_CNT);

	pr_info("cp12 am49 %s lines=%08x w=%u r=%u mod6=%08x req6=%08x rdy6=%08x blocked=%u\n",
		when, lc, (lc >> 16) & 0xffff, lc & 0xffff,
		cp12_read(p, RAW_OUTER, AM49_MOD6),
		cp12_read(p, RAW_OUTER, 0x354), cp12_read(p, RAW_OUTER, 0x374),
		am47_blocked(p));
}

/* The four input-format fields the vendor never lets us see: log, do not guess. */
static inline void am49_log_fmt(struct cp12 *p, const char *when)
{
	u32 sel = cp12_read(p, RAW_OUTER, 0x64);
	u32 f2 = cp12_read(p, RAW_OUTER, 0x74);
	u32 f3 = cp12_read(p, RAW_OUTER, 0x78);

	pr_info("cp12 am49 fmt %s ufo_sel_r5=%u pix_bus_r5=%u rawi_r5_fmt=%02x sel=%08x fmt2=%08x fmt3=%08x\n",
		when, (sel >> 14) & 3, (f2 >> 14) & 3, (f3 >> 24) & 0xff, sel, f2, f3);
}

static int am49_start(struct cp12 *p)
{
	const u32 geometry[AM49_RAWI_SAVE - 1] = {
		0, 0, 0, AM49_SRC_ROW - 1, AM49_SRC_ROWS - 1, AM49_SRC_STRIDE,
	};
	unsigned int i;
	int ret;

	if (!p->armed || !p->raw_ready || !p->power_verified || !cp12_healthy(p))
		return -EIO;
	if (!p->stats || p->stats_iova != AM33_STATS_IOVA)
		return -EPERM;
	p->rawi_mod6_saved = cp12_read(p, RAW_OUTER, AM49_MOD6);
	p->rawi_trig_saved = cp12_read(p, RAW_OUTER, AM49_RAWI_TRIG);
	/* Admit only a channel that is already disabled; we own what we touch. */
	if (p->rawi_mod6_saved & AM49_RAWI_R5_EN)
		return -EBUSY;
	for (i = 0; i < AM49_RAWI_SAVE; i++)
		p->rawi_saved[i] = cp12_read(p, RAW_OUTER, AM49_RAWI_R5_BASE + i * 4);
	p->rawi_touched = true;

	ret = cp12_write(p, RAW_OUTER, AM49_MOD6, p->rawi_mod6_saved | AM49_RAWI_R5_EN);
	if (ret)
		return ret;
	if (!(cp12_read(p, RAW_OUTER, AM49_MOD6) & AM49_RAWI_R5_EN))
		return -EIO;

	ret = cp12_write(p, RAW_OUTER, AM49_RAWI_R5_BASE, am49_src_iova(p));
	for (i = 0; !ret && i < ARRAY_SIZE(geometry); i++)
		ret = cp12_write(p, RAW_OUTER, AM49_RAWI_R5_BASE + 4 + i * 4, geometry[i]);
	if (ret)
		return ret;
	/* Vendor order: toggle_db(), rwfbc_inc_setup(), then the trigger. */
	ret = cp12_modify(p, RAW_OUTER, 0x60, BIT(4), 0);
	(void)cp12_read(p, RAW_OUTER, 0x60);
	ret = ret ?: cp12_modify(p, RAW_OUTER, 0x60, BIT(4), BIT(4));
	{
		u32 en = cp12_read(p, RAW_OUTER, CP12_WFBC_EN);

		ret = ret ?: cp12_write(p, RAW_OUTER, CP12_WFBC_INC, en);
		pr_info("cp12 am49 wfbc enqueue mask=%08x result=%d\n", en, ret);
	}
	if (ret)
		return ret;
	am49_log_fmt(p, "before-trigger");
	ret = cp12_write(p, RAW_OUTER, AM49_RAWI_TRIG, AM49_RAWI_R5_TRIG);
	pr_info("cp12 am49 rawi start iova=%08x row=%u stride=%u rows=%u mod6=%08x err=%08x result=%d\n",
		am49_src_iova(p), AM49_SRC_ROW, AM49_SRC_STRIDE, AM49_SRC_ROWS,
		cp12_read(p, RAW_OUTER, AM49_MOD6),
		cp12_read(p, RAW_OUTER, AM49_RAWI_ERR), ret);
	return ret;
}

static int am49_restore(struct cp12 *p)
{
	unsigned int i;
	int ret = 0, step;

	if (!p->rawi_touched)
		return 0;
	ret = cp12_write(p, RAW_OUTER, AM49_MOD6, p->rawi_mod6_saved);
	if (ret || cp12_read(p, RAW_OUTER, AM49_MOD6) != p->rawi_mod6_saved)
		ret = ret ?: -EIO;
	for (i = 0; i < AM49_RAWI_SAVE; i++) {
		step = cp12_write(p, RAW_OUTER, AM49_RAWI_R5_BASE + i * 4, p->rawi_saved[i]);
		ret = ret ?: step;
	}
	p->rawi_touched = false;
	return ret;
}
