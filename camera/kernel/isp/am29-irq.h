/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM29_IRQ_H
#define CMF_AM29_IRQ_H
#include <linux/interrupt.h>
#include <linux/of_irq.h>
#include <linux/irq.h>
struct am29_irq {
 struct cp12 *probe;
 int sof_irq;
 bool sof_registered;
 u32 sof_irq_saved;
 atomic_t sof_status,sof_pending,sof_error,sof_cq_status,sof_cq_pending;
 unsigned int sof_irqs;
};
static irqreturn_t am29_sof_irq(int irq,void *data)
{
 struct am29_irq *h=data;
 u32 status=h->probe->ops->raw_irq_status(h->probe);
 atomic_or(status,&h->sof_status);
 /* Clear CQ-done too; forward it to the worker, never lose a read-clear bit. */
 atomic_or(h->probe->ops->cq_irq_status(h->probe),&h->sof_cq_pending);
 if(status&CP12_RAW_ERRORS) { atomic_cmpxchg(&h->sof_error,0,-EIO);return IRQ_HANDLED; }
 if(!(status&AM29_RAW_SOF)) return IRQ_HANDLED;
 atomic_inc(&h->sof_pending);return IRQ_WAKE_THREAD;
}
static irqreturn_t am29_sof_thread(int irq,void *data)
{
 struct am29_irq *h=data;struct cp12 *p=h->probe;
 unsigned int pending=atomic_xchg(&h->sof_pending,0);
 int ret;
 if(!READ_ONCE(p->sof_active) || atomic_read(&h->sof_error) || !pending) return IRQ_HANDLED;
 h->sof_irqs+=pending;
 if(p->sof_reapplies>=AM29_SOF_LIMIT) return IRQ_HANDLED;
 ret=pending==1 ? am29_reapply(p) : -EOVERFLOW;
 if(ret) atomic_cmpxchg(&h->sof_error,0,ret);
 return IRQ_HANDLED;
}
static inline int am29_irq_start(struct cp12 *p,struct am29_irq *h,int irq)
{
 int ret;unsigned int i;
 h->probe=p;h->sof_irq=irq;
 for(i=1;i<8;i++)
  if(i!=5 && cp12_read(p,RAW_OUTER,0x100+0x10*i)) return -EBUSY;
 h->sof_irq_saved=cp12_read(p,RAW_OUTER,0x100);
 if(h->sof_irq_saved) return -EBUSY; /* no unmanaged interrupt sources */
 atomic_set(&h->sof_status,0);atomic_set(&h->sof_pending,0);atomic_set(&h->sof_error,0);
 atomic_set(&h->sof_cq_status,p->cq_status);atomic_set(&h->sof_cq_pending,0);
 /* Clear stale SOF once while VF is still off. */
 atomic_or(p->ops->raw_irq_status(p),&h->sof_status);
 ret=request_threaded_irq(h->sof_irq,am29_sof_irq,am29_sof_thread,IRQF_ONESHOT,"cmf-cp12-am29-rawa",h);
 if(ret) return ret;
 WRITE_ONCE(h->sof_registered,true);WRITE_ONCE(p->sof_active,true);
 ret=cp12_write(p,RAW_OUTER,0x100,AM29_RAW_SOF);
 ret=am29_reg_check(p,0x100,AM29_RAW_SOF,ret);
 pr_info("cp12 am29 RAW SOF irq=%d enabled=%u limit=%u result=%d\n",h->sof_irq,!ret,AM29_SOF_LIMIT,ret);
 return ret;
}
static inline int am29_irq_stop(struct cp12 *p,struct am29_irq *h)
{
 int ret;
 /* Mask the source, then synchronize/free before any restore, unmap or scratch use. */
 WRITE_ONCE(p->sof_active,false);
 ret=cp12_write(p,RAW_OUTER,0x100,0);
 ret=am29_reg_check(p,0x100,0,ret);
 if(h->sof_registered) {
  synchronize_irq(h->sof_irq);free_irq(h->sof_irq,h);
  WRITE_ONCE(h->sof_registered,false);
 }
 p->raw_status|=atomic_xchg(&h->sof_status,0);
 ret=ret ?: cp12_write(p,RAW_OUTER,0x100,h->sof_irq_saved);
 ret=am29_reg_check(p,0x100,h->sof_irq_saved,ret);
 pr_info("cp12 am29 IRQ drained irqs=%u reapplies=%u thread_result=%d inflight=%u restore_result=%d\n",
  h->sof_irqs,p->sof_reapplies,atomic_read(&h->sof_error),p->cq_inflight,ret);
 /* A completed but failed worker is a probe result, not an IRQ restore failure. */
 return ret;
}

#endif
