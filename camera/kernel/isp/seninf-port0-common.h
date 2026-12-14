/* SPDX-License-Identifier: GPL-2.0-only */
/* One-shot port 0 trial derived from NothingOSS 5f75a3b1. */
struct seninf_port0_op {
	u32 address;
	u32 mask;
	u32 value;
	u32 readback_mask;
	bool use_polarity;
	u8 trim_shift_plus_one;
};

struct seninf_port0_failure {
	u32 address, value, expected, mask;
};

struct seninf_port0_trace {
	struct seninf_port0_failure first, *words;
	size_t count, capacity;
};

#include "seninf-port0-ops.h"

static const u32 seninf_port0_pages[] = {
	0x11c80000, 0x11c81000, 0x11c82000, 0x11c84000,
	0x11c85000, 0x11c86000, 0x1a00e000,
};

static void __iomem *seninf_port0_reg(void __iomem **pages, u32 address)
{
	unsigned int i;

	if (!IS_ALIGNED(address, sizeof(u32)))
		return NULL;
	for (i = 0; i < ARRAY_SIZE(seninf_port0_pages); i++)
		if ((address & ~(SZ_4K - 1)) == seninf_port0_pages[i])
			return pages[i] + (address & (SZ_4K - 1));

	return NULL;
}

static int seninf_port0_run_ops_report(struct device *dev, void __iomem **pages,
				       const struct seninf_port0_op *ops,
				       size_t count, bool shutting_down, u32 trim,
				       struct seninf_port0_trace *trace)
{
	const struct seninf_port0_op *op;
	void __iomem *reg;
	u32 value, expected, actual;
	size_t i;
	int ret = 0;

	for (i = 0; i < count; i++) {
		op = &ops[i];
		if (!op->address) {
			udelay(op->value);
			continue;
		}
		reg = seninf_port0_reg(pages, op->address);
		if (!reg) {
			if (trace && !trace->first.address)
				trace->first.address = op->address;
			return -EINVAL;
		}

		expected = op->value;
		if (op->trim_shift_plus_one) {
			if (!trim)
				continue;
			expected = ((trim >> (op->trim_shift_plus_one - 1)) & 0x1f)
				   << __ffs(op->mask);
		}
		if (op->use_polarity &&
		    (readl(seninf_port0_reg(pages, 0x11c82008)) & GENMASK(17, 12)))
			expected = 0;

		value = expected;
		if (op->mask != U32_MAX)
			value |= readl(reg) & ~op->mask;
		writel(value, reg);
		if (!op->readback_mask)
			continue;
		actual = readl(reg);
		if (trace && trace->count < trace->capacity)
			trace->words[trace->count++] = (struct seninf_port0_failure) {
				op->address, actual, expected & op->readback_mask, op->readback_mask,
			};

		if ((actual & op->readback_mask) != (expected & op->readback_mask)) {
			if (trace && !trace->first.address)
				trace->first = (struct seninf_port0_failure) {
					op->address, actual, expected & op->readback_mask, op->readback_mask,
				};
			dev_err(dev, "port 0 %s op %zu at %#x mask %#x expected %#x, found %#x\n",
				shutting_down ? "shutdown" : "setup", i, op->address,
				op->readback_mask, expected & op->readback_mask, actual & op->readback_mask);
			ret = -EIO;
			if (!shutting_down)
				return ret;
		}
	}

	return ret;
}

static inline int seninf_port0_run_ops(struct device *dev, void __iomem **pages,
				      const struct seninf_port0_op *ops,
				      size_t count, bool shutting_down, u32 trim)
{
	return seninf_port0_run_ops_report(dev, pages, ops, count, shutting_down, trim, NULL);
}

static int seninf_port0_check_idle_mac_report(struct device *dev, void __iomem **pages,
					      struct seninf_port0_failure *failure)
{
	static const struct {
		u32 offset;
		const char *name;
	} status[] = {
		{ 0xbc, "IRQ_G1_STATUS" },
		{ 0xc4, "IRQ_MULTI_ERR_FRAME_SYNC_STATUS" },
		{ 0xc8, "IRQ_STATUS" },
		{ 0xd4, "PACKET_STATUS" },
		{ 0xd8, "GEN_SHORT_PACKET_STATUS" },
		{ 0xdc, "PACKET_CNT_STATUS" },
		{ 0x3a8, "ECC_CRC_ERR_COUNT" },
	};
	static const u32 mac_bases[] = { 0x11c85000, 0x11c86000 };
	unsigned int port, i;
	u32 address, value;
	int ret = 0;

	for (port = 0; port < ARRAY_SIZE(mac_bases); port++) {
		for (i = 0; i < ARRAY_SIZE(status); i++) {
			address = mac_bases[port] + status[i].offset;
			value = readl(seninf_port0_reg(pages, address));
			if (failure)
				dev_info(dev, "port 0 MAC %c %s addr=%#x value=%#x expected=0 mask=%#x\n",
					 'A' + port, status[i].name, address, value, U32_MAX);
			else
				dev_info(dev, "port 0 MAC %c %s %#x\n", 'A' + port, status[i].name, value);
			if (value) {
				if (failure && !failure->address)
					*failure = (struct seninf_port0_failure) { address, value, 0, U32_MAX };
				ret = -EIO;
			}
		}
	}

	return ret;
}

static inline int seninf_port0_check_idle_mac(struct device *dev, void __iomem **pages)
{
	return seninf_port0_check_idle_mac_report(dev, pages, NULL);
}

/* Vendor MAC CSI0 header: last packet, packet counter, received size, errors. */
#define CMF_MAC_IRQ_STATUS 0xc8
#define CMF_MAC_PACKET_STATUS 0xd4
#define CMF_MAC_PACKET_COUNT 0xdc
#define CMF_MAC_RECEIVED_SIZE 0x308
#define CMF_MAC_ERROR_RATE6 0x3a8
#define CMF_MAC_ECC_CRC_IRQ (BIT(3) | BIT(4) | BIT(6))
#define CMF_RAW10_PACKET 0x2b
#define CMF_RAW10_LINE_BYTES 2880
#define CMF_RAW10_FRAME_LINES 1296

