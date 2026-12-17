#ifndef __KERN_SCHEDULE_SCHED_RR_H__
#define __KERN_SCHEDULE_SCHED_RR_H__

#include <sched.h>

extern struct sched_class default_sched_class;
extern struct sched_class stride_sched_class;
// 【lab6 T5 Challenge 1】其他基本调度算法（kern/schedule/sched_basic.c）
extern struct sched_class fifo_sched_class;
extern struct sched_class sjf_sched_class;
extern struct sched_class srtf_sched_class;
extern struct sched_class prio_sched_class;
extern struct sched_class mlfq_sched_class;
// 【lab6 T6 Challenge 2】简化版 Linux CFS（kern/schedule/sched_cfs.c）
extern struct sched_class cfs_sched_class;

#endif /* !__KERN_SCHEDULE_SCHED_RR_H__ */

