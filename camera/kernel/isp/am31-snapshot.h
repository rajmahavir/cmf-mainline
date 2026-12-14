/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM31_SNAPSHOT_H
#define CMF_AM31_SNAPSHOT_H
#define AM31_SNAPSHOT_BYTES 189952
#define AM31_SKIP 0xdeadc1eaU
static const u32 am31_lengths[]={0x8000,0x8000,0x8000,0x6000,0x8000,0x8000,0x500,0x100};
static inline bool am31_skip(unsigned int bank,unsigned int off)
{
 return bank<6 && ((off>=0x104 && off<=0x184 && (off-0x104)%0x10==0) ||
 (off>=0x204 && off<=0x244 && (off-0x204)%8==0));
}
#endif
