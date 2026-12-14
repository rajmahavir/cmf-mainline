/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CMF_AM63_ROUTE_H
#define CMF_AM63_ROUTE_H

#define AM63_VCORE_GATE 0x1b20402c
#define AM63_VCORE_APB BIT(1)
#define AM63_ROUTE_SAMPLES 128
#define AM63_INTERVAL_US 500
#define AM63_NO_VCORE U32_MAX

struct am63_route_sample {
	s64 us;
	u32 larb16, larb17, common0, common1;
	u32 vcore_ccu, vcore_main;
};

static inline bool am63_vcore_access(bool domain_on, u32 gate)
{
	/* Vendor cam_vcore_mm0_dis uses no_setclr_inv (bit set = enabled). */
	return domain_on && gate != AM63_NO_VCORE && (gate & AM63_VCORE_APB);
}

static inline bool am63_sample_due(unsigned int samples, s64 previous, s64 now)
{
	return samples < AM63_ROUTE_SAMPLES && (!samples || now - previous >= AM63_INTERVAL_US);
}
#endif
