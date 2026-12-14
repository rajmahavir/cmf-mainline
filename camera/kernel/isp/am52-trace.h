/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Am52 Q2T: dense, read-only trace of the window in which Q2 pixels flow.
 * Every poll iteration from AM52_START_US reads REQ1-8/RDY1-8, the TG state,
 * error count and frame size, and (IMGO on only) the IMGO live position via
 * the DMA debug mux, which is written once and restored by am47_restore().
 * A sample is stored when any non-position word changes or AM52_KEEP_US has
 * passed since the last stored sample. The window ends AM52_TAIL_US after
 * the first blocked handshake, at AM52_END_US, or when the buffer is full.
 */
#include <linux/delay.h>

#define AM52_START_US	14000
#define AM52_END_US	60000
#define AM52_TAIL_US	16000
#define AM52_KEEP_US	250
#define AM52_POS_SEL	0x217

static inline bool am52_same(const struct am52_sample *a, const struct am52_sample *b)
{
	return !memcmp(a->req, b->req, sizeof(a->req)) && !memcmp(a->rdy, b->rdy, sizeof(a->rdy)) &&
	       a->tg_state == b->tg_state && a->err_cnt == b->err_cnt && a->frame_size == b->frame_size;
}

static int am52_open(struct cp12 *p)
{
	u32 selected;
	int ret;

	if (!p->imgo)
		return 0;
	p->dbg_saved = cp12_read(p, RAW_OUTER, 0x4070) & GENMASK(24, 0);
	if (p->dbg_saved & GENMASK(23, 0))
		return -EBUSY;
	selected = p->dbg_saved | AM52_POS_SEL;
	p->dbg_mux_dirty = true;
	ret = cp12_write(p, RAW_OUTER, 0x4070, selected);
	if (ret || (cp12_read(p, RAW_OUTER, 0x4070) & GENMASK(24, 0)) != selected)
		return ret ?: -EIO;
	p->am52_mux_set = true;
	return 0;
}

static int am52_close(struct cp12 *p)
{
	int ret;

	if (p->am52_done)
		return 0;
	p->am52_done = true;
	ret = am47_restore(p);
	pr_info("cp12 am52 window closed stored=%u reads=%u full=%u blocked_us=%lld restore=%d\n",
		p->am52_n, p->am52_reads, p->am52_n >= AM52_SAMPLES, p->am52_blocked_us, ret);
	return ret;
}

static int am52_poll(struct cp12 *p)
{
	struct am52_sample s;
	unsigned int i;
	s64 us;
	int ret;

	if (!p->am52 || p->am52_done)
		return 0;
	us = ktime_us_delta(p->ops->now(p), p->q2_start);
	if (us < AM52_START_US)
		return 0;
	if (!p->am52_started) {
		if (!p->armed || !p->raw_ready || !p->power_verified || !cp12_healthy(p))
			return -EIO;
		p->am52_started = true;
		ret = am52_open(p);
		if (ret) {
			int r = am52_close(p);
			return ret ?: r;
		}
	}
	memset(&s, 0, sizeof(s));
	s.us = us;
	for (i = 0; i < 8; i++) {
		s.req[i] = cp12_read(p, RAW_OUTER, 0x340 + 4 * i);
		s.rdy[i] = cp12_read(p, RAW_OUTER, 0x360 + 4 * i);
	}
	s.tg_state = cp12_read(p, RAW_OUTER, CP12_TG_STATE);
	s.err_cnt = cp12_read(p, RAW_OUTER, AM34_TG_FRM_CNT);
	s.frame_size = cp12_read(p, RAW_OUTER, 0x738);
	if (p->am52_mux_set) {
		s.pos_outer = cp12_read(p, RAW_OUTER, 0x4074);
		s.pos_inner = cp12_read(p, RAW_INNER, 0x4074);
	}
	p->am52_reads++;
	if (p->am52_blocked_us < 0 && (s.req[0] & ~s.rdy[0] & s.req[5] & ~s.rdy[5] & BIT(0)))
		p->am52_blocked_us = us;
	if (!p->am52_n || !am52_same(&s, &p->am52_trace[p->am52_n - 1]) ||
	    us - p->am52_trace[p->am52_n - 1].us >= AM52_KEEP_US)
		p->am52_trace[p->am52_n++] = s;
	if (p->am52_n >= AM52_SAMPLES || us >= AM52_END_US ||
	    (p->am52_blocked_us >= 0 && us >= p->am52_blocked_us + AM52_TAIL_US))
		return am52_close(p);
	return 0;
}

static void am52_report(struct cp12 *p)
{
	unsigned int i;

	if (!p->am52)
		return;
	pr_info("cp12 am52 trace samples=%u reads=%u started=%u done=%u mux=%u blocked_us=%lld\n",
		p->am52_n, p->am52_reads, p->am52_started, p->am52_done, p->am52_mux_set,
		p->am52_blocked_us);
	for (i = 0; i < p->am52_n; i++) {
		const struct am52_sample *s = &p->am52_trace[i];

		pr_info("cp12 am52 s=%u us=%lld tg=%08x err=%08x size=%08x pos=%08x/%08x req=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x rdy=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
			i, s->us, s->tg_state, s->err_cnt, s->frame_size, s->pos_outer, s->pos_inner,
			s->req[0], s->req[1], s->req[2], s->req[3], s->req[4], s->req[5], s->req[6], s->req[7],
			s->rdy[0], s->rdy[1], s->rdy[2], s->rdy[3], s->rdy[4], s->rdy[5], s->rdy[6], s->rdy[7]);
		if ((i & 31) == 31)
			msleep(2); /* let the log reader drain; report runs in process context */
	}
}
