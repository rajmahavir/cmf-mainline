/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_CP12_AM15_SENINF_H
#define CMF_CP12_AM15_SENINF_H

#define AM15_GCSR 0x17f04
#define AM15_CSI_S0 0x0a20
#define AM15_CSI_CH0 0x0a60
#define AM15_CSI_CH1 0x0a64
#define AM15_MUX_SOURCE (MUX6 + 0x004)
#define AM18_PCSR_EXPECTED (PCSR34 + 0x014)
#define AM15_TAG_VC (PCSR34 + 0x020)
#define AM15_TAG_DT (PCSR34 + 0x024)

enum am15_variant { AM15_A, AM15_B, AM15_C };

static const struct {
	u32 off, mask, value;
} am15_csi[] = {
	{ AM15_CSI_S0, BIT(0) | GENMASK(5, 4) | GENMASK(12, 8) | GENMASK(21, 16),
	  0x002b0011 },
	{ AM15_CSI_CH0, BIT(8), BIT(8) },
	{ AM15_CSI_CH1, BIT(8), BIT(8) },
};

struct am15_csi_state {
	u32 saved[ARRAY_SIZE(am15_csi)];
	unsigned int attempted;
};

static int am15_csi_program(struct cp9 *p, const struct cp9_route_io *io,
			    struct am15_csi_state *state)
{
	unsigned int i;

	if (!p->translated)
		return -EPERM;
	for (i = 0; i < ARRAY_SIZE(am15_csi); i++)
		state->saved[i] = io->read(p, am15_csi[i].off);
	for (i = 0; i < ARRAY_SIZE(am15_csi); i++) {
		u32 off = am15_csi[i].off, mask = am15_csi[i].mask;
		u32 word = (state->saved[i] & ~mask) | am15_csi[i].value;
		u32 actual;

		/* A failed readback still requires restoring the attempted write. */
		state->attempted++;
		io->write(p, off, word);
		actual = io->read(p, off);
		pr_info("am15 csi off=%04x saved=%08x active=%08x expected=%08x\n",
			off, state->saved[i], actual, word);
		if (actual != word)
			return -EIO;
	}
	return 0;
}

/* CP10 ordering: configure the route while disabled, then enable MUX and PCSR. */
static int am15_route_program(struct cp9 *p, const struct cp9_route_io *io,
			      const u32 *saved, enum am15_variant variant, bool preview)
{
	unsigned int i;
	int ret;

	if (variant == AM15_A && !preview)
		return cp9_program_route(p, io, saved);
	for (i = 0; i < ARRAY_SIZE(route_regs); i++) {
		u32 off = route_regs[i].off, value = route_regs[i].value;

		if (off == AM15_MUX_SOURCE && variant != AM15_A)
			value |= BIT(0);
		if (variant == AM15_C && (off == AM15_TAG_VC || off == AM15_TAG_DT))
			value &= ~BIT(7);
		if (preview && off == AM18_PCSR_EXPECTED)
			value = AM18_PCSR_SIZE;
		ret = cp9_set_route_word(p, io, off, route_regs[i].mask, value, NULL);
		if (ret)
			return ret;
	}
	ret = cp9_set_route_word(p, io, MUX6, BIT(0), BIT(0), NULL);
	if (!ret)
		ret = cp9_set_route_word(p, io, PCSR34, BIT(7), BIT(7), NULL);
	return ret ?: cp9_check_route(p, io, saved, false);
}

static int am15_csi_restore(struct cp9 *p, const struct cp9_route_io *io,
			    const struct am15_csi_state *state)
{
	unsigned int i;
	int ret = 0;

	if (state->attempted && !p->translated)
		return -EPERM;
	for (i = state->attempted; i-- > 0;) {
		u32 off = am15_csi[i].off, mask = am15_csi[i].mask;
		int err;

		io->write(p, off, (io->read(p, off) & ~mask) | (state->saved[i] & mask));
		err = cp9_teardown_word(p, "am15-csi-restore", RX_BASE + off,
					io->read(p, off), state->saved[i], U32_MAX);
		ret = ret ?: err;
	}
	return ret;
}

/* The existing route restore writes these words back. Verify the full words. */
static int am15_route_restore_check(struct cp9 *p, const struct cp9_route_io *io,
				    const u32 *saved, enum am15_variant variant, bool preview)
{
	unsigned int i;
	int ret = 0;

	if (variant == AM15_A && !preview)
		return 0;
	for (i = 0; i < ARRAY_SIZE(route_regs); i++) {
		u32 off = route_regs[i].off;
		int err;

		if (!(preview && off == AM18_PCSR_EXPECTED) &&
		    off != AM15_MUX_SOURCE &&
		    !(variant == AM15_C && (off == AM15_TAG_VC || off == AM15_TAG_DT)))
			continue;
		err = cp9_teardown_word(p, "am15-route-exact-restore", RX_BASE + off,
					io->read(p, off), saved[i], U32_MAX);
		ret = ret ?: err;
	}
	return ret;
}

#endif
