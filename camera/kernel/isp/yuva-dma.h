/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_YUVA_DMA_H
#define CMF_YUVA_DMA_H

#include <linux/errno.h>
#include <linux/types.h>

#define CP12_Y_BASE	0x4200
#define CP12_UV_BASE	0x42b0
#define CP12_DMA_ERR	0x34
#define CP12_SLOT_IOVA	0x30010000U
#define CP12_NV21_WIDTH	1440U
#define CP12_NV21_HEIGHT 1082U
#define CP12_NV21_STRIDE 1472U
#define CP12_NV21_UV_OFFSET 0x185000U
#define CP12_NV21_BYTES	0x248000U

struct cp12_dma_words {
	u32 unnamed;
	u32 con[5];
	u16 tail_offset;
	u32 tail_value;
};

typedef int (*cp12_dma_write)(void *context, unsigned int yuv_offset, u32 value);

static inline int cp12_dma_program(void *context, cp12_dma_write write, u32 slot_iova,
				   const struct cp12_dma_words words[2])
{
	unsigned int channel, word;
	int ret;

	if (slot_iova != CP12_SLOT_IOVA)
		return -EINVAL;
	for (channel = 0; channel < 2; channel++) {
		u16 tail = words[channel].tail_offset;

		if (tail < CP12_DMA_ERR || tail >= CP12_UV_BASE - CP12_Y_BASE || tail % 4)
			return -EINVAL;
	}
	for (channel = 0; channel < 2; channel++) {
		unsigned int base = channel == 0 ? CP12_Y_BASE : CP12_UV_BASE;
		const struct cp12_dma_words *stock = &words[channel];
		const u32 program[] = {
			[0x00 / 4] = slot_iova + (channel == 0 ? 0 : CP12_NV21_UV_OFFSET),
			[0x04 / 4] = 0,
			[0x08 / 4] = 0,
			[0x0c / 4] = 0,
			[0x10 / 4] = CP12_NV21_WIDTH - 1,
			[0x14 / 4] = (channel == 0 ? CP12_NV21_HEIGHT : CP12_NV21_HEIGHT / 2) - 1,
			[0x18 / 4] = CP12_NV21_STRIDE,
			[0x1c / 4] = stock->unnamed,
			[0x20 / 4] = stock->con[0],
			[0x24 / 4] = stock->con[1],
			[0x28 / 4] = stock->con[2],
			[0x2c / 4] = stock->con[3],
			[0x30 / 4] = stock->con[4],
		};

		for (word = 0; word < sizeof(program) / sizeof(program[0]); word++) {
			ret = write(context, base + word * 4, program[word]);
			if (ret)
				return ret;
		}
		if (stock->tail_offset != CP12_DMA_ERR) {
			ret = write(context, base + stock->tail_offset, stock->tail_value);
			if (ret)
				return ret;
		}
	}
	return 0;
}

#endif
