/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM60_SMI_H
#define CMF_AM60_SMI_H

#include <linux/io.h>
#include <linux/kernel.h>

#define AM60_LARB16 0x1a026000
#define AM60_LARB17 0x1a027000
#define AM60_COMMON0 0x1a005000
#define AM60_COMMON1 0x1a006000
#define AM60_VCORE 0x1b203000

/* Vendor mtk-smi.c register definitions and MT6878 config tables.
 * Read the known config/status words and omit clamp command aliases.
 * LARB17 exposes eight ports. Sample the same eight on LARB16 as a control.
 */
static const u16 am60_common_offsets[] = {
	0x100, 0x104, 0x108, 0x10c, 0x110, 0x220, 0x234, 0x238, 0x23c,
	0x244, 0x300, 0x3c0, 0x400, 0x404, 0x408, 0x40c, 0x440, 0x444,
};

static const u16 am60_larb_offsets[] = {
	0x000, 0x00c, 0x020, 0x024, 0x040, 0x060, 0x070, 0x078,
	0x07c, 0x080, 0x0f0, 0x500, 0x524, 0x5f0,
};

static const u16 am60_larb_port_offsets[] = {
	0x100, 0x200, 0x280, 0x300, 0x380, 0x700, 0x780,
};

static void am60_read_word(const char *sample, u32 pa, void __iomem *base,
			   u16 offset)
{
	pr_info("cmf-am60 sample=%s bank=%08x off=%03x val=%08x\n",
		sample, pa, offset, readl(base + offset));
}

static void am60_read_bank(const char *sample, u32 pa, void __iomem *base)
{
	unsigned int i, port;
	unsigned int common_words = ARRAY_SIZE(am60_common_offsets);

	if (pa != AM60_LARB16 && pa != AM60_LARB17) {
		for (i = 0; i < common_words; i++) {
			u16 off = am60_common_offsets[i];

			if (pa == AM60_VCORE && ((off >= 0x10c && off <= 0x110) ||
						(off >= 0x408 && off <= 0x40c)))
				continue;
			am60_read_word(sample, pa, base, off);
		}
		return;
	}

	for (i = 0; i < ARRAY_SIZE(am60_larb_offsets); i++)
		am60_read_word(sample, pa, base, am60_larb_offsets[i]);
	for (i = 0; i < ARRAY_SIZE(am60_larb_port_offsets); i++)
		for (port = 0; port < 8; port++)
			am60_read_word(sample, pa, base,
				       am60_larb_port_offsets[i] + 4 * port);
}
#endif
