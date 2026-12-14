/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM23_OWNER_H
#define CMF_AM23_OWNER_H
#include <linux/types.h>
struct device;
struct module;
/* New offline owner ABI; absent on installed 104c. Resolve before acquisition. */
extern int mt6878_disp_iommu_rawa_cq_map(struct device *, struct module *,
 void (*stop)(void *), void *, u64 *, dma_addr_t[2]);
/* Am33: CQ pair plus the RAW A statistics extent (iova[2]). */
extern int mt6878_disp_iommu_rawa_stats_map(struct device *, struct module *,
 void (*stop)(void *), void *, u64 *, dma_addr_t[3]);
#endif
