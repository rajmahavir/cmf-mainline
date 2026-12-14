/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM61_LARB_LIMIT_H
#define CMF_AM61_LARB_LIMIT_H

#define AM61_LARB_LIMIT 0x200
#define AM61_LINUX_LIMIT 0x7f7f
#define AM61_STOCK_LIMIT 0x0202
#define AM61_POLL_MS 120
#define AM61_STALL_US 2000
#define AM61_YUV_WRITER_DONE GENMASK(10, 9)
#define AM61_YUV_INT2_STATUSX 0x118

static bool am61_can_access(struct cp12 *p)
{
	return p->am61 && p->armed && p->guard_passed && p->power_verified;
}

static int am61_write_limit(struct cp12 *p, u32 value)
{
	int ret = p->ops->write(p, LARB17, AM61_LARB_LIMIT, value);
	u32 actual = cp12_read(p, LARB17, AM61_LARB_LIMIT);

	return ret ?: (actual == value ? 0 : -EIO);
}

static int am61_apply_limit(struct cp12 *p)
{
	u32 current_limit;
	int ret;

	if (!am61_can_access(p) || !cp12_healthy(p) || !cp12_no_ostd(p) ||
	    ((cp12_read(p, RAW_OUTER, CP12_TG_VF) |
	      cp12_read(p, RAW_INNER, CP12_TG_VF)) & BIT(0)))
		return -EBUSY;
	current_limit = cp12_read(p, LARB17, AM61_LARB_LIMIT);
	if (current_limit != AM61_LINUX_LIMIT) {
		pr_info("cp12 am61 limit refused actual=%08x expected=%08x\n",
			current_limit, AM61_LINUX_LIMIT);
		return -ESTALE;
	}

	p->am61_limit_saved = current_limit;
	p->am61_limit_dirty = true;
	ret = am61_write_limit(p, AM61_STOCK_LIMIT);
	pr_info("cp12 am61 limit apply old=%08x new=%08x result=%d\n",
		current_limit, AM61_STOCK_LIMIT, ret);
	return ret;
}

static int am61_restore_limit(struct cp12 *p)
{
	int ret;

	if (!p->am61_limit_dirty)
		return 0;
	if (!am61_can_access(p) || !cp12_healthy(p) || !cp12_no_ostd(p) ||
	    !cp12_tg_off(p))
		return -EBUSY;
	ret = am61_write_limit(p, p->am61_limit_saved);
	pr_info("cp12 am61 limit restore value=%08x result=%d\n",
		p->am61_limit_saved, ret);
	if (!ret)
		p->am61_limit_dirty = false;
	return ret;
}

static bool am61_stall(struct cp12 *p, u32 external, ktime_t now)
{
	/* Am59 signature: TG and SEP both backpressured, with TG at 0x107. */
	if (!external ||
	    (cp12_read(p, RAW_OUTER, CP12_TG_STATE) & GENMASK(13, 0)) != 0x107 ||
	    (cp12_read(p, RAW_OUTER, 0x340) & GENMASK(1, 0)) != GENMASK(1, 0) ||
	    (cp12_read(p, RAW_OUTER, 0x360) & GENMASK(1, 0))) {
		p->am61_blocked_at = 0;
		return false;
	}
	if (!p->am61_blocked_at)
		p->am61_blocked_at = now;
	return ktime_us_delta(now, p->am61_blocked_at) >= AM61_STALL_US;
}

#endif
