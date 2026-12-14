/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MT6878_CAM_VCORE_GATE_H
#define MT6878_CAM_VCORE_GATE_H

#include <linux/errno.h>
#include <linux/io.h>
#include <linux/spinlock.h>

/* Power must be checked before touching this bank. The fixture uses the same
 * update path with synthetic MMIO and a refused power status. */
static inline int mt6878_cam_vcore_update(void __iomem *reg, u32 mask,
					 spinlock_t *lock, int power_status,
					 bool enable)
{
	unsigned long flags;
	u32 before, expected, after;

	if (power_status)
		return power_status;
	spin_lock_irqsave(lock, flags);
	before = readl(reg);
	if (enable && (before & mask)) {
		spin_unlock_irqrestore(lock, flags);
		return -EBUSY;
	}
	expected = enable ? before | mask : before & ~mask;
	writel(expected, reg);
	after = readl(reg);
	spin_unlock_irqrestore(lock, flags);
	return after == expected ? 0 : -EIO;
}

#endif
