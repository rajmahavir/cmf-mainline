/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM33_STATS_H
#define CMF_AM33_STATS_H
/*
 * Am33 S: the seven RAW A statistics writers, each pointed at its own
 * 512 KiB slot of the owner's write-only statistics extent. Geometry and CON
 * words come from stock (private, hash-gated); FBC is disabled so no writer
 * waits on a software read count. Order matches stock MOD5 0x778.
 */
#define AM33_STATS_IOVA		0x303a8000U
#define AM33_STATS_POOL_OFFSET	0x3a8000U
#define AM33_STATS_BYTES	0x400000U
#define AM33_STATS_SLOT		0x80000U
#define AM33_STATS_CANARY	SZ_4K
#define AM33_STATS_DMAS		7
#define AM33_STATS_WORDS	9	/* +0x10 XSIZE .. +0x30 CON4 */
#define AM33_MOD5_STOCK		0x778U
#define AM33_SAVE_WORDS		15	/* +0x00 .. +0x34, then FBC CTL1 */
/* Am35 V: LSCI_R1 reads a 32 KiB table (stock 2048 B x 16 lines, stride 2048) from the free 8th slot. */
#define AM35_LSCI_BASE		0x4660
#define AM35_LSCI_WORDS		8	/* +0x00 base .. +0x1c */
#define AM35_LSCI_SLOT		7
#define AM35_LSCI_BYTES		0x8000U
#define AM35_LSC_EN		BIT(4)	/* MOD3 LSC_R1 */
#define AM35_LSCI_EN		BIT(18)	/* MOD6 LSCI_R1 */
#define AM36_LTM_EN		BIT(7)	/* MOD3 LTM_R1 */
#define AM36_IMAGE_TABLE_FIRST	344	/* am31_dest index of RAW 0x6000 */
/* Am40 Z: the RAW words of Am31's unresolved set that differ from stock (Am39 dump). */
static const u16 am40_z_off[] = { 0x1008, 0x1010, 0x1018, 0x1020, 0x2594 };
#define AM40_Z_WORDS ARRAY_SIZE(am40_z_off)
/* Am41 Q: IMGO_R1 (LARB16 port 5) writes 128 RAW10 rows of 2320 px into stats slot 7. */
#define AM41_IMGO_BASE		0x4760
#define AM41_IMGO_SAVE		7	/* +0x00 base .. +0x18 stride */
#define AM41_IMGO_ROW		2900U	/* 2320 px x 10 bit, packed */
#define AM41_IMGO_STRIDE	2912U
#define AM41_IMGO_ROWS		128U
#define AM41_IMGO_EXTENT	(AM41_IMGO_STRIDE * AM41_IMGO_ROWS)
/* Am55: IMGO at tap 2 writes 2 bytes a pixel (Am54), so one 2320 px line is 4640 B. */
#define AM55_IMGO_ROW		4640U
#define AM55_IMGO_STRIDE	4640U
#define AM55_IMGO_ROWS		100U
#define AM55_IMGO_EXTENT	(AM55_IMGO_STRIDE * AM55_IMGO_ROWS)
/* Am56: the tap-2 stream carries ~592 B (296 px x 2 B, 296 = 0x128) per input line (Am54/Am55). */
#define AM56_IMGO_ROW		592U
#define AM56_IMGO_STRIDE	592U
#define AM56_IMGO_ROWS		800U
#define AM56_IMGO_EXTENT	(AM56_IMGO_STRIDE * AM56_IMGO_ROWS)
/* Am57: a whole 1744-line frame of the 296 px tap-2 line, in slots 5-7. */
#define AM57_IMGO_ROWS		1744U
#define AM57_IMGO_EXTENT	(AM56_IMGO_STRIDE * AM57_IMGO_ROWS)
#define AM57_IMGO_SLOT		5U
#define AM57_LTMSHO_OFF		(4U * AM33_STATS_SLOT + 0x40000U)
#define AM57_FHO_OFF		(4U * AM33_STATS_SLOT + 0x60000U)
#define AM41_IMGO_ERR		0x4794
#define AM41_IMGO_FBC		0x3d00
#define AM41_IMGO_EN		BIT(0)	/* MOD5 IMGO_R1 */

static const char *const am33_dma_name[AM33_STATS_DMAS] = {
	"FLKO", "TSFSO", "AAO", "AAHO", "LTMSO", "LTMSHO", "FHO",
};
static const u16 am33_dma_base[AM33_STATS_DMAS] = {
	0x4900, 0x4a40, 0x4980, 0x49c0, 0x4ac0, 0x4b00, 0x4810,
};
static const u16 am33_fbc_ctl1[AM33_STATS_DMAS] = {
	0x3d48, 0x3d28, 0x3d20, 0x3d10, 0x3d30, 0x3d38, 0x3d08,
};
/* Vendor initialize(): FLKO, AAO and AAHO double-SOF error suppression. */
static const bool am33_err_workaround[AM33_STATS_DMAS] = {
	true, false, true, true, false, false, false,
};

/* Bytes the writer may produce, from stock XSIZE/YSIZE/STRIDE. */
static inline u32 am33_extent(const u32 *w)
{
	u64 x = (u64)w[0] + 1, y = (u64)w[1] + 1, stride = w[2];

	return (u32)min_t(u64, U32_MAX, stride ? stride * y : x * y);
}

/* Refuse the private file unless every writer fits its slot with a canary. */
static inline int am33_validate(const u32 *words)
{
	unsigned int i;

	for (i = 0; i < AM33_STATS_DMAS; i++) {
		const u32 *w = words + i * AM33_STATS_WORDS;
		u32 extent = am33_extent(w);

		if (!extent || extent > AM33_STATS_SLOT - AM33_STATS_CANARY ||
		    (w[2] && w[2] < w[0] + 1))
			return -E2BIG;
	}
	return 0;
}
#endif
