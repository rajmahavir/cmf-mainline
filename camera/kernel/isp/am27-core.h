/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM27_CORE_H
#define CMF_AM27_CORE_H
/* Included after the existing read/write, latch and admission helpers. */
static const struct { enum cp12_bank bank; u16 off; } am27_reset_words[] = {
 { RAW_OUTER,0x310 },{ RAW_OUTER,0x314 },{ YUV_OUTER,0x310 },{ YUV_OUTER,0x314 },
 { RAW_OUTER,0x14 },{ RAW_INNER,0x14 },{ RAW_OUTER,0x2350 },{ RAW_OUTER,0x4070 }
};
static inline int am27_write(struct cp12 *p,enum cp12_bank b,u16 off,u32 value)
{
 if(!p->stock_reset || !p->reset_window || !p->armed || !p->guard_passed ||
    !p->power_verified || (p->vf_attempted && (cp12_read(p,RAW_OUTER,CP12_TG_VF)&1)) || !cp12_healthy(p)) return -EPERM;
 /* Exactly the vendor-authorized MOD6 inner exception. No other inner write. */
 if(b==RAW_INNER && off==0x14) return p->ops->write(p,b,off,value);
 if((b==LARB16 || b==LARB17) && (off==0x70 || (off>=0x380 && off<=0x3fc)))
  return p->ops->write(p,b,off,value);
 if(b==CAMSYS_MAIN && (off==0xd4 || off==0xd8)) return p->ops->write(p,b,off,value);
 return cp12_write(p,b,off,value);
}
static inline bool am27_topdebug(enum cp12_bank b,u16 off)
{
 return (b==RAW_OUTER || b==RMS_OUTER || b==YUV_OUTER) && (off==0x3f0 || off==0x3f8);
}
static inline int am27_checked(struct cp12 *p,enum cp12_bank b,u16 off,u32 v,u32 mask)
{
 int ret=am27_write(p,b,off,v);
 u32 read=cp12_read(p,b,off),diff=read^v;
 if(am27_topdebug(b,off) || ret || (diff&mask))
  pr_info("cp12 am27-private bank=%u off=%04x written=%08x read=%08x diff=%08x masked_diff=%08x mask=%08x write_result=%d diagnostic_only=%u\n",
          b,off,v,read,diff,diff&mask,mask,ret,am27_topdebug(b,off));
 /* Readback of these debug selectors is observational, on apply and restore.
  * Actual access/guard failures remain errors; no gate is bypassed. */
 return ret ?: (am27_topdebug(b,off) || !(diff&mask) ? 0 : -EIO);
}
static inline bool am27_all_idle(struct cp12 *p)
{
 u32 c=cp12_read(p,RAW_OUTER,0x4098),d=cp12_read(p,RAW_OUTER,0x409c);
 u32 r=cp12_read(p,RAW_OUTER,0x4068),s=cp12_read(p,RAW_OUTER,0x406c);
 unsigned int i;
 static const unsigned int shifts[]={0,8,16,24};
 static const u32 debug[]={0x506,0x508,0x50c,0x50e};
 for(i=0;i<4;i++)
  if(!(r&BIT(4+i)) && !((c>>shifts[i])&1)) r|=BIT(4+i);
 if(!(s&BIT(3)) && !(d&1)) s|=BIT(3);
 if(!(s&BIT(4)) && !(d&BIT(8))) s|=BIT(4);
 if(!(r&BIT(8)) && !(d&BIT(16))) r|=BIT(8);
 if(!(r&BIT(9)) && !(d&BIT(24))) r|=BIT(9);
 if(r!=0x37ffffff || s!=0x1ff ||
    cp12_read(p,YUV_OUTER,0x4068)!=CP12_YUV_IDLE) return false;
 for(i=0;i<ARRAY_SIZE(debug);i++) {
  if(am27_write(p,RAW_OUTER,0x4070,debug[i]) ||
     !(cp12_read(p,RAW_OUTER,0x4074)&BIT(19))) return false;
 }
 return true;
}
static inline int am27_snapshot(struct cp12 *p)
{
 unsigned int i;
 if(!p->stock_reset) return 0;
 if(!p->init_words || !p->ops->reset_delay || !cp12_tg_off(p) || !cp12_no_ostd(p)) return -EPERM;
 for(i=0;i<ARRAY_SIZE(am27_init);i++)
  p->init_saved[i]=cp12_read(p,am27_init[i].bank,am27_init[i].off);
 for(i=0;i<ARRAY_SIZE(am27_reset_words);i++)
  p->reset_saved[i]=cp12_read(p,am27_reset_words[i].bank,am27_reset_words[i].off);
 p->reset_saved_valid=true;return 0;
}
static inline int am27_reset_init(struct cp12 *p)
{
 unsigned int i;
 int ret;
 ktime_t until;
 u32 mod6;
 if(!p->stock_reset) return 0;
 ret=am27_snapshot(p);if(ret) return ret;
 p->reset_window=true;
 for(i=0;i<4;i++) {
  ret=am27_checked(p,am27_reset_words[i].bank,am27_reset_words[i].off,~0U,~0U);
  if(ret) goto out;
 }
 mod6=p->reset_saved[4]|GENMASK(11,8);
 ret=am27_checked(p,RAW_OUTER,0x14,mod6,~0U);
 ret=ret ?: am27_checked(p,RAW_INNER,0x14,mod6,~0U);
 ret=ret ?: am27_write(p,RAW_OUTER,0xc4,0);
 if(ret) goto out;
 p->reset_uncertain=true;
 ret=am27_write(p,RAW_OUTER,0xc4,BIT(0));if(ret) goto out;
 until=ktime_add_us(p->ops->now(p),5000);
 for(;;) {
  if(!cp12_healthy(p)) { ret=-EIO;goto out; }
  if((cp12_read(p,RAW_OUTER,0xc4)&BIT(1)) || am27_all_idle(p)) break;
  if(!ktime_before(p->ops->now(p),until)) { ret=-ETIMEDOUT;goto out; }
  p->ops->reset_delay(p);
 }
 ret=am27_write(p,RAW_OUTER,0xc4,BIT(2));
 ret=ret ?: am27_write(p,RAW_OUTER,0xc4,0);if(ret) goto out;
 p->reset_uncertain=false;
 ret=am27_checked(p,RAW_OUTER,0x14,p->reset_saved[4],~0U);
 ret=ret ?: am27_checked(p,RAW_INNER,0x14,p->reset_saved[4],~0U);
 for(i=0;i<4 && !ret;i++) ret=am27_checked(p,am27_reset_words[i].bank,am27_reset_words[i].off,0,~0U);
 ret=ret ?: am27_write(p,RAW_OUTER,0x2350,1);
 ret=ret ?: am27_write(p,RAW_OUTER,0x2350,0);
 if(ret) goto out;
 /* Exact trace order, including initialize, topdebug, FIFOs, HALT and ultra.
  * Read-modify ultra bit 3; never copy trace translation/bank bits. */
 for(i=0;i<ARRAY_SIZE(am27_init);i++) {
  const struct am27_target *t=&am27_init[i];
  u32 v=t->ultra ? (cp12_read(p,t->bank,t->off)&~BIT(3)) : p->init_words[i];
  ret=am27_checked(p,t->bank,t->off,v,t->mask);
  if(ret) { pr_err("cp12 am27 init refusal index=%u bank=%u off=%04x\n",i,t->bank,t->off);goto out; }
 }
out:
 p->reset_window=false;
 pr_info("cp12 am27 reset-init result=%d uncertain=%u init_words=%u\n",ret,p->reset_uncertain,(unsigned int)ARRAY_SIZE(am27_init));
 return ret;
}
static inline int am27_restore(struct cp12 *p)
{
 unsigned int i;
 int ret=0,step;
 if(!p->reset_saved_valid) return 0;
 if(p->reset_uncertain || p->cq_inflight) return -EBUSY;
 /* Stop has cleared VF before config restoration. Exception scope remains narrow. */
 p->reset_window=true;
 for(i=0;i<ARRAY_SIZE(am27_init);i++) {
  const struct am27_target *t=&am27_init[i];
  step=am27_checked(p,t->bank,t->off,p->init_saved[i]&t->mask,t->mask);ret=ret ?: step;
 }
 for(i=0;i<ARRAY_SIZE(am27_reset_words);i++) {
  step=am27_checked(p,am27_reset_words[i].bank,am27_reset_words[i].off,p->reset_saved[i],~0U);
  ret=ret ?: step;
 }
 p->reset_window=false;
 pr_info("cp12 am27 config-restore result=%d words=%u\n",ret,(unsigned int)(ARRAY_SIZE(am27_init)+ARRAY_SIZE(am27_reset_words)));
 if(!ret) p->reset_saved_valid=false;
 return ret;
}
#endif
