/* SPDX-License-Identifier: GPL-2.0-only */
/* RAW DMA debug mux, using CP10's ISP7SP IMGO_R1 selectors. */
static bool am47_blocked(struct cp12 *p)
{
	return (cp12_read(p, RAW_OUTER, 0x354) & ~cp12_read(p, RAW_OUTER, 0x374) &
		cp12_read(p, RAW_OUTER, 0x340) & ~cp12_read(p, RAW_OUTER, 0x360) & BIT(0));
}

static int am47_restore(struct cp12 *p)
{
	int ret;

	if (!p->dbg_mux_dirty)
		return 0;
	ret = cp12_write(p, RAW_OUTER, 0x4070, p->dbg_saved);
	if (ret || (cp12_read(p, RAW_OUTER, 0x4070) & GENMASK(24, 0)) != p->dbg_saved)
		return ret ?: -EIO;
	p->dbg_mux_dirty = false;
	return 0;
}

static int am47_sample(struct cp12 *p, unsigned int slot, s64 us, bool blocked)
{
	struct am47_sample *s = &p->dbg_samples[slot];
	unsigned int i;
	int ret = 0, restored;

	if (!p->armed || !p->raw_ready || !p->power_verified || !cp12_healthy(p))
		return -EIO;
	p->dbg_saved = cp12_read(p, RAW_OUTER, 0x4070) & GENMASK(24, 0);
	/* Q2 baseline is mux 0. Keep its CRC-enable bit on every write. */
	if (p->dbg_saved & GENMASK(23, 0))
		return -EBUSY;
	s->valid = false;
	s->us = us;
	s->blocked_before = blocked;
	s->inner_echo = 0;
	p->dbg_mux_dirty = true;
	for (i = 0; i < ARRAY_SIZE(am47_selectors); i++) {
		u32 selected = p->dbg_saved | am47_selectors[i];

		ret = cp12_write(p, RAW_OUTER, 0x4070, selected);
		if (ret || (cp12_read(p, RAW_OUTER, 0x4070) & GENMASK(24, 0)) != selected) {
			ret = ret ?: -EIO;
			break;
		}
		if ((cp12_read(p, RAW_INNER, 0x4070) & GENMASK(24, 0)) == selected)
			s->inner_echo |= BIT(i);
		s->outer[i] = cp12_read(p, RAW_OUTER, 0x4074);
		s->inner[i] = cp12_read(p, RAW_INNER, 0x4074);
	}
	restored = am47_restore(p);
	s->blocked_after = am47_blocked(p);
	s->end_us = ktime_us_delta(p->ops->now(p), p->q2_start);
	s->valid = !ret && !restored;
	return restored ?: ret;
}

static int am47_poll(struct cp12 *p)
{
	s64 us = ktime_us_delta(p->ops->now(p), p->q2_start);
	bool blocked;

	if (p->dbg_samples[3].valid)
		return 0;
	blocked = am47_blocked(p);
	if (!p->dbg_samples[2].valid && blocked)
		return am47_sample(p, 2, us, true);
	if (p->dbg_samples[2].valid) {
		if (us >= p->dbg_samples[2].us + 16000)
			return am47_sample(p, 3, us, blocked);
	} else if (us >= 125000) {
		return am47_sample(p, 3, us, blocked);
	} else if (us >= p->dbg_samples[1].us + 500) {
		return am47_sample(p, 1, us, false);
	}
	return 0;
}

static void am47_report(struct cp12 *p)
{
	static const char * const phase[] = { "baseline", "last-clear", "first-blocked", "late" };
	unsigned int i, j;

	for (i = 0; i < ARRAY_SIZE(phase); i++) {
		struct am47_sample *s = &p->dbg_samples[i];

		if (!s->valid)
			continue;
		pr_info("cp12 am47 phase=%s us=%lld end_us=%lld blocked=%u/%u inner_echo=%03x restored=1\n",
			phase[i], s->us, s->end_us, s->blocked_before, s->blocked_after, s->inner_echo);
		for (j = 0; j < ARRAY_SIZE(am47_selectors); j++)
			pr_info("cp12 am47 phase=%s sel=%06x outer=%08x inner=%08x\n",
				phase[i], am47_selectors[j], s->outer[j], s->inner[j]);
	}
}
