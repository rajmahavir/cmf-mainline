/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM65_CREDIT_H
#define CMF_AM65_CREDIT_H

#define AM65_POLL_MS 120
#define AM65_STALL_US 2000
#define AM65_YUV_WRITER_DONE GENMASK(10, 9)
#define AM65_YUV_INT2_STATUSX 0x118

static bool am65_stall(struct cp12 *p, u32 external, ktime_t now)
{
	/* Am59 signature: TG and SEP both backpressured, with TG at 0x107. */
	if (!external ||
	    (cp12_read(p, RAW_OUTER, CP12_TG_STATE) & GENMASK(13, 0)) != 0x107 ||
	    (cp12_read(p, RAW_OUTER, 0x340) & GENMASK(1, 0)) != GENMASK(1, 0) ||
	    (cp12_read(p, RAW_OUTER, 0x360) & GENMASK(1, 0))) {
		p->am65_blocked_at = 0;
		return false;
	}
	if (!p->am65_blocked_at)
		p->am65_blocked_at = now;
	return ktime_us_delta(now, p->am65_blocked_at) >= AM65_STALL_US;
}

#endif
