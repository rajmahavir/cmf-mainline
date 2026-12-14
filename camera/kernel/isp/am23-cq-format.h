/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM23_CQ_FORMAT_H
#define CMF_AM23_CQ_FORMAT_H
#include <linux/byteorder/generic.h>
#include <linux/string.h>
/* 12-byte format is capture-derived; GPL defines slice metadata, not opcodes.
 * Every transfer is a singleton; no unbounded count, address or opcode input. */
#define AM23_CQ_IOVA 0x303a2000ULL
#define AM23_CQ_POOL_OFFSET 0x3a2000U
#define AM23_CQ_MAP_BYTES 0x4000U
#define AM23_CQ_BLOB_BYTES 0x4000U	/* Am36 W: room for the 1,836-word RAW table */
#define AM23_CQ_SUB_OFFSET 0x0f80U
#define AM23_CQ_DATA_OFFSET 0x1000U
#define AM23_CQ_END 0x06000000U
#define AM23_CQ_MAIN_WORDS (ARRAY_SIZE(am16_destinations) + 1)
#define AM23_CQ_MAIN_BYTES ((AM23_CQ_MAIN_WORDS + 1) * 12)
#define AM23_CQ_SUB_BYTES 24U
/* Am36 W: stock MAIN#11-14 burst-load RAW 0x6000-0x7cac (511, 511, 511, 303 words). */
#define AM36_TABLE_DESCS 4U
#define AM36_TABLE_WORDS 1836U
static const struct { u16 off, words; } am36_bursts[AM36_TABLE_DESCS] = {
 { 0x6000, 511 }, { 0x67fc, 511 }, { 0x6ff8, 511 }, { 0x77f4, 303 },
};
static inline unsigned int am23_main_words(bool table) { return AM23_CQ_MAIN_WORDS + (table ? AM36_TABLE_DESCS : 0); }
static inline unsigned int am23_main_bytes(bool table) { return (am23_main_words(table) + 1) * 12; }
static inline unsigned int am23_data_words(bool table) { return AM23_CQ_MAIN_WORDS + (table ? AM36_TABLE_WORDS : 0); }
struct am23_desc { __le32 control, lo, hi; } __packed;
struct am23_blob { u8 bytes[AM23_CQ_BLOB_BYTES]; };
static inline u32 am23_control(enum cp12_bank bank, u16 offset)
{
 return ((bank == RAW_OUTER ? 6U : bank == RMS_OUTER ? 8U : 10U) << 26) | offset;
}
static inline void am23_desc_set(struct am23_desc *d, u32 control, u64 addr)
{
 d->control=cpu_to_le32(control); d->lo=cpu_to_le32(lower_32_bits(addr));
 d->hi=cpu_to_le32(upper_32_bits(addr));
}
static inline u32 am36_burst_control(unsigned int k)
{
 return (6U << 26) | ((u32)(am36_bursts[k].words - 1) << 16) | am36_bursts[k].off;
}
static inline int am23_blob_build(struct am23_blob *b, const u32 *sealed, u64 iova, size_t bytes,u32 tg_mode,const u32 *table)
{
 struct am23_desc *main, *sub;
 __le32 *payload;
 unsigned int i,k,w;
 BUILD_BUG_ON(511 + 511 + 511 + 303 != AM36_TABLE_WORDS);
 if (!b || !sealed || iova != AM23_CQ_IOVA || bytes != AM23_CQ_MAP_BYTES ||
     am23_main_bytes(true) > AM23_CQ_SUB_OFFSET ||
     AM23_CQ_SUB_OFFSET + AM23_CQ_SUB_BYTES > AM23_CQ_DATA_OFFSET ||
     AM23_CQ_DATA_OFFSET + am23_data_words(true) * 4 > sizeof(*b)) return -EINVAL;
 memset(b,0,sizeof(*b)); main=(void *)b->bytes;
 sub=(void *)(b->bytes+AM23_CQ_SUB_OFFSET); payload=(void *)(b->bytes+AM23_CQ_DATA_OFFSET);
 for(i=0;i<ARRAY_SIZE(am16_destinations);i++) {
  payload[i]=cpu_to_le32(sealed[i]);
  am23_desc_set(&main[i],am23_control(am16_destinations[i].bank,am16_destinations[i].offset),
                iova+AM23_CQ_DATA_OFFSET+4*i);
 }
 /* Am34: the CQ carries the variant's TG mode (T adds TIME_STP_EN). */
 if(tg_mode!=0x06000031 && tg_mode!=0x06010031) return -EINVAL;
 payload[i]=cpu_to_le32(tg_mode);
 am23_desc_set(&main[i],am23_control(RAW_OUTER,CP12_TG_CMOS),iova+AM23_CQ_DATA_OFFSET+4*i);
 i++;
 if(table) {
  for(w=0;w<AM36_TABLE_WORDS;w++) payload[AM23_CQ_MAIN_WORDS+w]=cpu_to_le32(table[w]);
  for(k=0,w=0;k<AM36_TABLE_DESCS;w+=am36_bursts[k].words,k++,i++)
   am23_desc_set(&main[i],am36_burst_control(k),iova+AM23_CQ_DATA_OFFSET+4*(AM23_CQ_MAIN_WORDS+w));
 }
 am23_desc_set(&main[i],AM23_CQ_END,0);
 /* Vendor apply_cq refuses size=0. SUB repeats sealed RAW DONE_SEL and END. */
 am23_desc_set(&sub[0],am23_control(RAW_OUTER,0x94),iova+AM23_CQ_DATA_OFFSET+2*4);
 am23_desc_set(&sub[1],AM23_CQ_END,0);
 return 0;
}
static inline int am23_blob_validate(const struct am23_blob *b,const u32 *sealed,u64 iova,size_t bytes,u32 tg_mode,const u32 *table)
{
 const struct am23_desc *main=(const void *)b->bytes;
 const struct am23_desc *sub=(const void *)(b->bytes+AM23_CQ_SUB_OFFSET);
 const __le32 *data=(const void *)(b->bytes+AM23_CQ_DATA_OFFSET);
 const bool t=table!=NULL;
 unsigned int i,k,w;
 if(!sealed || iova!=AM23_CQ_IOVA || bytes!=AM23_CQ_MAP_BYTES) return -EINVAL;
 for(i=0;i<AM23_CQ_MAIN_WORDS;i++) {
  u32 ctrl=i<ARRAY_SIZE(am16_destinations) ?
   am23_control(am16_destinations[i].bank,am16_destinations[i].offset) : am23_control(RAW_OUTER,CP12_TG_CMOS);
  u64 ptr=(u64)le32_to_cpu(main[i].lo) | (u64)le32_to_cpu(main[i].hi)<<32;
  if(le32_to_cpu(main[i].control)!=ctrl || ptr!=iova+AM23_CQ_DATA_OFFSET+i*4 ||
     le32_to_cpu(data[i])!=(i<ARRAY_SIZE(am16_destinations) ? sealed[i] : tg_mode)) return -EINVAL;
 }
 if(t) {
  for(k=0,w=0;k<AM36_TABLE_DESCS;w+=am36_bursts[k].words,k++,i++) {
   u64 ptr=(u64)le32_to_cpu(main[i].lo) | (u64)le32_to_cpu(main[i].hi)<<32;
   if(le32_to_cpu(main[i].control)!=am36_burst_control(k) ||
      ptr!=iova+AM23_CQ_DATA_OFFSET+4*(AM23_CQ_MAIN_WORDS+w)) return -EINVAL;
  }
  for(w=0;w<AM36_TABLE_WORDS;w++) if(le32_to_cpu(data[AM23_CQ_MAIN_WORDS+w])!=table[w]) return -EINVAL;
 }
 if(le32_to_cpu(main[i].control)!=AM23_CQ_END || main[i].lo || main[i].hi ||
    le32_to_cpu(sub[0].control)!=am23_control(RAW_OUTER,0x94) ||
    le32_to_cpu(sub[0].lo)!=lower_32_bits(iova+AM23_CQ_DATA_OFFSET+8) ||
    le32_to_cpu(sub[0].hi)!=upper_32_bits(iova+AM23_CQ_DATA_OFFSET+8) ||
    le32_to_cpu(sub[1].control)!=AM23_CQ_END || sub[1].lo || sub[1].hi) return -EINVAL;
 /* Exact zero padding prevents hidden descriptors, link opcodes or payload. */
 if(memchr_inv(b->bytes+am23_main_bytes(t),0,AM23_CQ_SUB_OFFSET-am23_main_bytes(t)) ||
    memchr_inv(b->bytes+AM23_CQ_SUB_OFFSET+AM23_CQ_SUB_BYTES,0,
               AM23_CQ_DATA_OFFSET-AM23_CQ_SUB_OFFSET-AM23_CQ_SUB_BYTES) ||
    memchr_inv(b->bytes+AM23_CQ_DATA_OFFSET+4*am23_data_words(t),0,
               AM23_CQ_BLOB_BYTES-AM23_CQ_DATA_OFFSET-4*am23_data_words(t))) return -EINVAL;
 return 0;
}
#endif
