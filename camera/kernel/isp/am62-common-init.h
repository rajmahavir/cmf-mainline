/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM62_COMMON_INIT_H
#define CMF_AM62_COMMON_INIT_H

#define AM62_COMMON_BASE 0x1a006000
#define AM62_COMMON_BUSY GENMASK(26, 13)

/* MT6878 vendor common-ID 19 resume row, in vendor write order. */
static const struct {
	u16 off;
	u32 linux_value;
	u32 stock_value;
} am62_common_words[] = {
	{ 0x100, 0x2,    0xa },
	{ 0x244, 0x7147, 0x2105 },
	{ 0x444, 0x0,    0x1 },
};

static bool am62_common_access(struct cp12 *p)
{
	return p->am62 && p->armed && p->guard_passed && p->power_verified;
}

static bool am62_common_quiet(struct cp12 *p)
{
	unsigned int i;

	for (i = 0; i < 4; i++)
		if (cp12_read(p, SMI_COMMON1, 0x400 + 4 * i) & AM62_COMMON_BUSY)
			return false;
	return true;
}

static int am62_write_common(struct cp12 *p, unsigned int index, u32 value)
{
	u16 off = am62_common_words[index].off;
	int ret = p->ops->write(p, SMI_COMMON1, off, value);
	u32 readback = cp12_read(p, SMI_COMMON1, off);

	ret = ret ?: (readback == value ? 0 : -EIO);
	pr_info("cp12 am62 common off=%03x write=%08x read=%08x result=%d\n",
		off, value, readback, ret);
	return ret;
}

static int am62_apply_common(struct cp12 *p)
{
	unsigned int i;

	if (!am62_common_access(p) || !cp12_healthy(p) || !cp12_no_ostd(p) ||
	    ((cp12_read(p, RAW_OUTER, CP12_TG_VF) |
	      cp12_read(p, RAW_INNER, CP12_TG_VF)) & BIT(0)) ||
	    !am62_common_quiet(p))
		return -EBUSY;
	if (cp12_read(p, LARB17, AM61_LARB_LIMIT) != AM61_LINUX_LIMIT ||
	    cp12_read(p, SMI_COMMON1, 0x220) || cp12_read(p, SMI_COMMON1, 0x3c0)) {
		pr_info("cp12 am62 LARB17 limit, BUS_SEL or clamp differs from baseline\n");
		return -ESTALE;
	}

	for (i = 0; i < ARRAY_SIZE(am62_common_words); i++) {
		u32 value = cp12_read(p, SMI_COMMON1, am62_common_words[i].off);

		if (value != am62_common_words[i].linux_value) {
			pr_info("cp12 am62 baseline mismatch off=%03x read=%08x expected=%08x\n",
				am62_common_words[i].off, value, am62_common_words[i].linux_value);
			return -ESTALE;
		}
		p->am62_saved[i] = value;
	}
	for (i = 0; i < ARRAY_SIZE(am62_common_words); i++) {
		int ret;

		p->am62_attempted = i + 1;
		ret = am62_write_common(p, i, am62_common_words[i].stock_value);
		if (ret)
			return ret;
	}
	return 0;
}

static int am62_restore_common(struct cp12 *p)
{
	unsigned int i;
	int ret = 0;

	if (!p->am62_attempted)
		return 0;
	if (!am62_common_access(p) || !cp12_healthy(p) || !cp12_no_ostd(p) ||
	    !cp12_tg_off(p) || !am62_common_quiet(p))
		return -EBUSY;

	for (i = p->am62_attempted; i > 0; i--) {
		int step = am62_write_common(p, i - 1, p->am62_saved[i - 1]);

		ret = ret ?: step;
	}
	if (!ret)
		p->am62_attempted = 0;
	pr_info("cp12 am62 common restore result=%d\n", ret);
	return ret;
}
#endif
