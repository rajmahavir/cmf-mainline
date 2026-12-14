/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_GC16B3C_PREVIEW_H
#define CMF_GC16B3C_PREVIEW_H

#include "gc16b3c-mode.h"

#include "cmf-gc16b3c-warm.h"

/*
 * Pinned NothingOSS gc16b3 preview and normal-video tables have identical
 * register order. Substitute the five preview bytes in place.
 */
static inline u8 gc16b3c_mode_byte(const struct gc16b3c_reg *reg, bool preview)
{
	if (preview) {
		switch (reg->reg) {
		case 0x0352:
		case 0x0354:
			return 0x04;
		case 0x034d:
			return 0x10;
		case 0x034e:
			return 0x06;
		case 0x034f:
			return 0xd0;
		}
	}
	return reg->val;
}

#endif
