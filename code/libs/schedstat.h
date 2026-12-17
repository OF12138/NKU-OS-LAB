#ifndef __LIBS_SCHEDSTAT_H__
#define __LIBS_SCHEDSTAT_H__

#include <defs.h>

/*
【lab6 T5 Challenge 1】调度统计，内核与用户程序共用的定义（与 libs/cowctl.h 的做法相同）。
时间单位都是时钟节拍 tick（10 ms，见 kern/driver/clock.c 的 timebase）。
  - arrive：进程变为可运行的时刻，即“到达时间”（do_fork 末尾 wakeup_proc 之前记录；
            设置了 lab6_set_delay 的子进程在 sched.c 的 sched_timer_wakeup 唤醒它时记录）；
  - first ：第一次被调度运行的时刻（schedule 选中它时记录），first - arrive 是响应时间；
  - finish：进程退出的时刻（do_exit 记录），finish - arrive 是周转时间；
  - cpu   ：实际占用 CPU 的节拍数（每个时钟中断给 current 记一次），周转时间 - cpu 就是等待时间；
  - runs  ：被调度运行的次数（schedule 每次选中 +1），反映上下文切换的多少；
  - burst ：进程声明的预计运行时间（SJF/SRTF 用，0 表示未知）；priority：lab6_priority。
*/
struct sched_stat {
    int pid;
    uint32_t burst;
    uint32_t priority;
    uint32_t arrive;
    int32_t first;     // -1 表示还没运行过
    uint32_t finish;   // 进程还在运行时为 0
    uint32_t cpu;
    uint32_t runs;
};

#endif /* !__LIBS_SCHEDSTAT_H__ */
