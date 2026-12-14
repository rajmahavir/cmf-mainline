/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM64_APB_VOTE_H
#define CMF_AM64_APB_VOTE_H

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include "am63-route.h"

static inline bool am64_available(bool domain_on, u32 word)
{
	return domain_on && word != AM63_NO_VCORE && !(word & AM63_VCORE_APB);
}

static inline struct clk_hw *am64_register_gate(struct device *dev, const char *name,
					       const struct clk_hw *parent,
					       void __iomem *reg, spinlock_t *lock)
{
	/* Vendor no-set/clear inverted gate: a CCF vote sets the bit. */
	return clk_hw_register_gate_parent_hw(dev, name, parent, 0, reg,
					      1, 0, lock);
}
#endif
