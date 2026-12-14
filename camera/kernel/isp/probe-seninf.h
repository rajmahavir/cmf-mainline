/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_RAWA_PROBE_SENINF_H
#define CMF_RAWA_PROBE_SENINF_H

#include "probe-core.h"

#define PCSR_RESET_WORD 0x007f8280

#define RX_BASE 0x1a00e000
#define RX_SIZE 0x18000
#define MUX(n) (0x0d00 + 0x1000 * (n))
#define PCSR(n) (0x17000 + 0x40 * (n))
/* Am34 U: built with CMF_RAW_MUX7, RAW A takes stock's mux 7 (cam-mux source 0x26). */
#ifdef CMF_RAW_MUX7
#define CMF_RAW_MUX_INDEX 7
#define TOP_MUX6_MASK 0x1f000000
#else
#define CMF_RAW_MUX_INDEX 6
#define TOP_MUX6_MASK 0x001f0000
#endif
#define MUX6 MUX(CMF_RAW_MUX_INDEX)
#define PCSR34 PCSR(34)
#define TOP_MUX_SEL 0x014
#define MUX6_VC (MUX6 + 0x100)
#define MUX6_VC_MASK (BIT(7) | GENMASK(4, 0))
#define RAW_SOURCE (0x22 + 4 * (CMF_RAW_MUX_INDEX - 6))
#define MUX_COUNT 13
#define PCSR_COUNT 43

static const u32 camsv_route[] = {
	MUX(4), MUX(4) + 4, MUX(4) + 8, MUX(4) + 0x10,
	PCSR(32), PCSR(32) + 4, PCSR(32) + 8,
	PCSR(32) + 0x14, PCSR(32) + 0x20, PCSR(32) + 0x24,
};

struct cp9_seninf_snapshot {
	u32 mux[MUX_COUNT], pcsr[PCSR_COUNT], pcsr34_page;
	u32 camsv[ARRAY_SIZE(camsv_route)];
	bool valid;
};

static const struct {
	u32 off, mask, value;
} route_regs[] = {
	{ TOP_MUX_SEL, TOP_MUX6_MASK, 0 },
	{ MUX6 + 0x004, GENMASK(10, 8) | GENMASK(3, 0), 0x308 },
	{ MUX6 + 0x008, BIT(17) | BIT(16) | BIT(3), BIT(3) },
	{ MUX6 + 0x010, U32_MAX, 0 },
	{ MUX6_VC, MUX6_VC_MASK, BIT(7) },
	{ PCSR34, GENMASK(22, 16) | GENMASK(10, 0), (RAW_SOURCE << 16) | 0x300 | RAW_SOURCE },
	{ PCSR34 + 0x004, GENMASK(26, 24) | GENMASK(15, 8) | BIT(7) | GENMASK(4, 0), 0xab80 },
	{ PCSR34 + 0x008, U32_MAX, 0 },
	{ PCSR34 + 0x014, U32_MAX, 0x05100900 },
	{ PCSR34 + 0x020, U32_MAX, 0x80 },
	{ PCSR34 + 0x024, U32_MAX, 0xab },
};

struct cp9_route_io {
	u32 (*read)(struct cp9 *p, u32 off);
	void (*write)(struct cp9 *p, u32 off, u32 value);
};

static u32 cp9_route_mask(u32 off)
{
	unsigned int i;

	if (off == MUX6)
		return BIT(0);
	for (i = 0; i < ARRAY_SIZE(route_regs); i++)
		if (route_regs[i].off == off)
			return route_regs[i].mask;
	return 0;
}

static int cp9_set_route_word(struct cp9 *p, const struct cp9_route_io *io,
			      u32 off, u32 mask, u32 value, const char *restore)
{
	u32 actual;

	if (!p->translated || !mask || mask & ~cp9_route_mask(off))
		return cp9_pixel_fail(p, "seninf-write-allowlist", RX_BASE + off, -EPERM);
	io->write(p, off, (io->read(p, off) & ~mask) | (value & mask));
	actual = io->read(p, off);
	if (restore)
		return cp9_teardown_word(p, restore, RX_BASE + off, actual, value & mask, mask);
	if ((actual & mask) != (value & mask))
		return cp9_pixel_bad_word(p, "seninf-write-readback", RX_BASE + off,
					  actual, value & mask, mask, -EIO);
	return 0;
}

static void cp9_save_route(struct cp9 *p, const struct cp9_route_io *io,
			   const struct cp9_seninf_snapshot *snapshot, u32 *saved)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(route_regs); i++) {
		u32 off = route_regs[i].off;

		if (off == PCSR34)
			saved[i] = snapshot->pcsr[34];
		else if (off == PCSR34 + 4)
			saved[i] = snapshot->pcsr34_page;
		else
			saved[i] = io->read(p, off);
		if (off == TOP_MUX_SEL || off == MUX6_VC)
			pr_info("seninf_route_word phase=saved addr=0x%08x value=0x%08x\n",
				RX_BASE + off, saved[i]);
	}
}

static int cp9_check_route(struct cp9 *p, const struct cp9_route_io *io,
			   const u32 *saved, bool restored)
{
	const char *phase = restored ? "restored" : "programmed";
	unsigned int i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(route_regs); i++) {
		u32 off = route_regs[i].off, value, expected = saved[i];

		if (off != TOP_MUX_SEL && off != MUX6_VC && off != PCSR34)
			continue;
		if (!restored)
			expected = (expected & ~route_regs[i].mask) | route_regs[i].value |
				   (off == PCSR34 ? BIT(7) : 0);
		value = io->read(p, off);
		pr_info("seninf_route_word phase=%s addr=0x%08x value=0x%08x expected=0x%08x\n",
			phase, RX_BASE + off, value, expected);
		if (restored) {
			int check = cp9_teardown_word(p, "seninf-exact-restore", RX_BASE + off,
						      value, expected, U32_MAX);

			ret = ret ?: check;
			continue;
		}
		if (value != expected) {
			pr_err("seninf_route_mismatch phase=%s addr=0x%08x value=0x%08x expected=0x%08x\n",
			       phase, RX_BASE + off, value, expected);
			ret = cp9_pixel_bad_word(p, "seninf-route-word", RX_BASE + off,
						 value, expected, U32_MAX, -EIO);
		}
	}
	return ret;
}

static int cp9_program_route(struct cp9 *p, const struct cp9_route_io *io, const u32 *saved)
{
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(route_regs); i++) {
		ret = cp9_set_route_word(p, io, route_regs[i].off,
					 route_regs[i].mask, route_regs[i].value, NULL);
		if (ret)
			return ret;
	}
	ret = cp9_set_route_word(p, io, MUX6, BIT(0), BIT(0), NULL);
	if (!ret)
		ret = cp9_set_route_word(p, io, PCSR34, BIT(7), BIT(7), NULL);
	return ret ?: cp9_check_route(p, io, saved, false);
}

static int cp9_restore_route(struct cp9 *p, const struct cp9_route_io *io,
			     const u32 *saved, u32 saved_mux)
{
	unsigned int i;
	int ret, err, mux;

	ret = cp9_set_route_word(p, io, PCSR34, BIT(7), 0, "pcsr34-disable");
	err = cp9_set_route_word(p, io, MUX6, BIT(0), 0, "mux6-disable");
	ret = ret ?: err;
	for (i = ARRAY_SIZE(route_regs); i-- > 0;) {
		err = cp9_set_route_word(p, io, route_regs[i].off, route_regs[i].mask,
					saved[i], "seninf-restore");
		ret = ret ?: err;
	}
	err = cp9_check_route(p, io, saved, true);
	mux = cp9_teardown_word(p, "mux6-restore", RX_BASE + MUX6,
				io->read(p, MUX6), saved_mux, U32_MAX);
	return ret ?: err ?: mux;
}

/* No IRQ status or monitor-enable registers are part of the stream sample. */
static const u32 cp9_hop_addresses[] = {
	0x11c850d0, 0x11c850d4, 0x11c850dc, 0x11c853a8,
	RX_BASE + MUX6 + 0x030, RX_BASE + MUX6 + 0x040, RX_BASE + MUX6 + 0x0a4,
	RX_BASE + PCSR34 + 0x018, 0x1a025f04,
};

static bool cp9_hop_read_allowed(u32 addr)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(cp9_hop_addresses); i++)
		if (cp9_hop_addresses[i] == addr)
			return true;
	return false;
}

static bool cp9_collect_hops(struct cp9 *p, u32 (*read)(struct cp9 *, u32), u32 *words)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(cp9_hop_addresses); i++) {
		u32 addr = cp9_hop_addresses[i];

		if (!cp9_hop_read_allowed(addr) || p->ops->faulted(p))
			return false;
		words[i] = read(p, addr);
	}
	return true;
}

static void cp9_seninf_capture(struct cp9 *p, struct cp9_seninf_snapshot *s,
			      u32 (*read)(struct cp9 *p, u32 offset))
{
	unsigned int i;

	if (s->valid)
		return;
	for (i = 0; i < MUX_COUNT; i++)
		s->mux[i] = read(p, MUX(i));
	for (i = 0; i < PCSR_COUNT; i++)
		s->pcsr[i] = read(p, PCSR(i));
	s->pcsr34_page = read(p, PCSR34 + 4);
	for (i = 0; i < ARRAY_SIZE(camsv_route); i++) {
		if (camsv_route[i] == MUX(4))
			s->camsv[i] = s->mux[4];
		else if (camsv_route[i] == PCSR(32))
			s->camsv[i] = s->pcsr[32];
		else
			s->camsv[i] = read(p, camsv_route[i]);
	}
	s->valid = true;
}

static void cp9_seninf_word(const char *group, unsigned int index, u32 offset,
			    u32 value, u32 expected, u32 mask)
{
	pr_info("seninf_sample group=%s index=%u addr=0x%08x value=0x%08x expected=0x%08x mask=0x%08x\n",
		group, index, RX_BASE + offset, value, expected, mask);
}

static void cp9_seninf_log(const struct cp9_seninf_snapshot *s)
{
	unsigned int i;

	for (i = 0; i < MUX_COUNT; i++)
		cp9_seninf_word("MUX", i, MUX(i), s->mux[i], 0, BIT(0));
	for (i = 0; i < PCSR_COUNT; i++) {
		if (PCSR(i) == PCSR34 || (s->pcsr[i] & BIT(7)))
			cp9_seninf_word("PCSR", i, PCSR(i), s->pcsr[i], PCSR_RESET_WORD, U32_MAX);
		else
			cp9_seninf_word("PCSR", i, PCSR(i), s->pcsr[i], 0, BIT(7));
	}
	cp9_seninf_word("PCSR_PAGE", 34, PCSR34 + 4, s->pcsr34_page, 0, GENMASK(26, 24));
	/* Saved words are context only, without an admission mask. */
	for (i = 0; i < ARRAY_SIZE(camsv_route); i++)
		cp9_seninf_word("CAMSV_SAVED", i, camsv_route[i], s->camsv[i], 0, 0);
}

static int cp9_seninf_idle(struct cp9 *p, const struct cp9_seninf_snapshot *s)
{
	unsigned int i;

	for (i = 0; i < MUX_COUNT; i++)
		if (s->mux[i] & BIT(0))
			return cp9_pixel_bad_word(p, "seninf-mux-enabled", RX_BASE + MUX(i),
						  s->mux[i], 0, BIT(0), -EBUSY);
	for (i = 0; i < PCSR_COUNT; i++)
		if ((s->pcsr[i] & BIT(7)) && s->pcsr[i] != PCSR_RESET_WORD)
			return cp9_pixel_bad_word(p, "seninf-pcsr-enabled", RX_BASE + PCSR(i),
						  s->pcsr[i], PCSR_RESET_WORD, U32_MAX, -EBUSY);
	if (s->pcsr[34] != PCSR_RESET_WORD)
		return cp9_pixel_bad_word(p, "seninf-pcsr34-reset", RX_BASE + PCSR34,
					  s->pcsr[34], PCSR_RESET_WORD, U32_MAX, -EBUSY);
	if (s->pcsr34_page & GENMASK(26, 24))
		return cp9_pixel_bad_word(p, "seninf-pcsr34-page", RX_BASE + PCSR34 + 4,
					  s->pcsr34_page, 0, GENMASK(26, 24), -EBUSY);
	return 0;
}

#endif
