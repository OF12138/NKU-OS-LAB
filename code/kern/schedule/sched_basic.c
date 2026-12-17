#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

/*
【lab6 T5 Challenge 1 2411264】其他基本调度算法：FIFO、SJF、SRTF、PRIO、MLFQ。
都按 struct sched_class 的五个接口实现，由 Makefile 的 SCHED 开关选择（make SCHED=fifo/sjf/srtf/prio/mlfq）。
与 RR、Stride 一样，正在运行的进程不在队列里，schedule() 先 dequeue 选中的进程，让出 CPU 时再 enqueue 回来。

  FIFO  先来先服务，非抢占：进程一直运行到阻塞或退出，时钟中断不让它让出 CPU。
  SJF   短作业优先，非抢占：每次从队列中选“预计运行时间”最短的进程（sched_burst，0 表示未知，排在最后）。
  SRTF  最短剩余时间优先，抢占式：按 burst - 已用 CPU 时间排序；每个时钟节拍检查队列中是否有剩余时间更短的进程，有就抢占。
  PRIO  静态优先级，抢占式：选 lab6_priority 最大的进程，同优先级按 FIFO 轮转（时间片 MAX_TIME_SLICE）；
        队列中出现优先级更高的进程时，下一个节拍抢占当前进程。没有老化，低优先级进程可能饥饿（报告中讨论）。
  MLFQ  多级反馈队列：3 级，时间片 2/4/8 个 tick。新进程进最高级；用完整个时间片就降一级（偏向短作业、交互型进程）；
        没用完就让出（阻塞、yield）则保持级别。每 MLFQ_BOOST 个节拍把所有进程提回最高级，避免长作业饥饿。
        高级别队列非空时，低级别进程在下一个节拍被抢占。

前四个调度类共用 rq->run_list 一条链表（选择时按各自的规则扫描），MLFQ 用自己的三条链表。
扫描是 O(n) 的，ucore 中可运行进程很少，这样写更直观；需要 O(log n) 时可以像 Stride 那样改用斜堆。
*/

/* ---------------- 共用：链表队列的入队 / 出队 ---------------- */

static void
list_rq_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

// 放到队尾；时间片为 0 或越界时补满（FIFO、SJF 不用时间片，补满也不影响）
static void
list_rq_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&(proc->run_link)));
    list_add_before(&(rq->run_list), &(proc->run_link));
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void
list_rq_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    rq->proc_num--;
}

// 按 key 选队列中 key 最小的进程；key 相同时取靠前的（先到先得），保证同等条件下按 FIFO 顺序
static struct proc_struct *
list_rq_pick_min(struct run_queue *rq, uint32_t (*key)(struct proc_struct *))
{
    struct proc_struct *best = NULL;
    list_entry_t *le = &(rq->run_list);
    while ((le = list_next(le)) != &(rq->run_list))
    {
        struct proc_struct *p = le2proc(le, run_link);
        if (best == NULL || key(p) < key(best))
        {
            best = p;
        }
    }
    return best;
}

/* ---------------- FIFO ---------------- */

static struct proc_struct *
fifo_pick_next(struct run_queue *rq)
{
    list_entry_t *le = list_next(&(rq->run_list));
    return (le == &(rq->run_list)) ? NULL : le2proc(le, run_link);
}

// 非抢占：时钟节拍不让当前进程让出 CPU
static void
fifo_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = list_rq_init,
    .enqueue = list_rq_enqueue,
    .dequeue = list_rq_dequeue,
    .pick_next = fifo_pick_next,
    .proc_tick = fifo_proc_tick,
};

/* ---------------- SJF（非抢占）---------------- */

// 预计运行时间；未声明（0）的进程当作无限长，排在所有已声明的进程之后
static uint32_t
burst_key(struct proc_struct *p)
{
    return p->sched_burst == 0 ? 0xFFFFFFFF : p->sched_burst;
}

static struct proc_struct *
sjf_pick_next(struct run_queue *rq)
{
    return list_rq_pick_min(rq, burst_key);
}

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = list_rq_init,
    .enqueue = list_rq_enqueue,
    .dequeue = list_rq_dequeue,
    .pick_next = sjf_pick_next,
    .proc_tick = fifo_proc_tick, // 非抢占
};

/* ---------------- SRTF（抢占式 SJF）---------------- */

// 剩余时间 = 预计运行时间 - 已用 CPU 时间（超出声明时按 1 计，仍算“快结束了”）；未声明的当作无限长
static uint32_t
remain_key(struct proc_struct *p)
{
    if (p->sched_burst == 0)
        return 0xFFFFFFFF;
    return p->sched_burst > p->sched_cpu ? p->sched_burst - p->sched_cpu : 1;
}

static struct proc_struct *
srtf_pick_next(struct run_queue *rq)
{
    return list_rq_pick_min(rq, remain_key);
}

// 每个节拍比较：队列中剩余时间最短的进程比当前进程还短，就抢占（新到达的短作业在一个节拍内得到 CPU）
static void
srtf_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    struct proc_struct *best = list_rq_pick_min(rq, remain_key);
    if (best != NULL && remain_key(best) < remain_key(proc))
    {
        proc->need_resched = 1;
    }
}

struct sched_class srtf_sched_class = {
    .name = "SRTF_scheduler",
    .init = list_rq_init,
    .enqueue = list_rq_enqueue,
    .dequeue = list_rq_dequeue,
    .pick_next = srtf_pick_next,
    .proc_tick = srtf_proc_tick,
};

/* ---------------- PRIO（静态优先级，抢占式，同级轮转）---------------- */

// lab6_priority 越大越优先；转换成“越小越优先”的 key 以复用 list_rq_pick_min
static uint32_t
prio_key(struct proc_struct *p)
{
    return 0xFFFFFFFF - p->lab6_priority;
}

static struct proc_struct *
prio_pick_next(struct run_queue *rq)
{
    return list_rq_pick_min(rq, prio_key);
}

// 时间片用完让出（schedule 把它放回队尾，同优先级的进程轮流运行）；队列中有优先级更高的进程时立即让出
static void
prio_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    struct proc_struct *best = list_rq_pick_min(rq, prio_key);
    if (proc->time_slice == 0 || (best != NULL && best->lab6_priority > proc->lab6_priority))
    {
        proc->need_resched = 1;
    }
}

struct sched_class prio_sched_class = {
    .name = "PRIO_scheduler",
    .init = list_rq_init,
    .enqueue = list_rq_enqueue,
    .dequeue = list_rq_dequeue,
    .pick_next = prio_pick_next,
    .proc_tick = prio_proc_tick,
};

/* ---------------- MLFQ（多级反馈队列）---------------- */

#define MLFQ_LEVELS 3
#define MLFQ_BOOST 100 // 每 100 个节拍（1 秒）把所有进程提回最高级
static list_entry_t mlfq_queue[MLFQ_LEVELS];
static uint32_t mlfq_ticks;

// 第 level 级的时间片：2、4、8 个 tick
static int
mlfq_quantum(uint32_t level)
{
    return 2 << level;
}

static void
mlfq_init(struct run_queue *rq)
{
    list_rq_init(rq);
    for (int i = 0; i < MLFQ_LEVELS; i++)
    {
        list_init(&mlfq_queue[i]);
    }
    mlfq_ticks = 0;
}

// 进入自己级别的队尾。时间片用完的进程在 proc_tick 里已经降级，这里按新级别补满时间片；
// 没用完就让出的进程保留剩余时间片和级别
static void
mlfq_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&(proc->run_link)));
    if (proc->sched_level >= MLFQ_LEVELS)
    {
        proc->sched_level = MLFQ_LEVELS - 1;
    }
    list_add_before(&mlfq_queue[proc->sched_level], &(proc->run_link));
    if (proc->time_slice <= 0 || proc->time_slice > mlfq_quantum(proc->sched_level))
    {
        proc->time_slice = mlfq_quantum(proc->sched_level);
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void
mlfq_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    rq->proc_num--;
}

// 最高的非空级别的队首
static struct proc_struct *
mlfq_pick_next(struct run_queue *rq)
{
    for (int i = 0; i < MLFQ_LEVELS; i++)
    {
        if (!list_empty(&mlfq_queue[i]))
        {
            return le2proc(list_next(&mlfq_queue[i]), run_link);
        }
    }
    return NULL;
}

// 周期性提升：把各级队列中的进程全部移到第 0 级（保持原有先后顺序），时间片重新按第 0 级计算
static void
mlfq_boost(struct proc_struct *running)
{
    for (int i = 1; i < MLFQ_LEVELS; i++)
    {
        while (!list_empty(&mlfq_queue[i]))
        {
            list_entry_t *le = list_next(&mlfq_queue[i]);
            struct proc_struct *p = le2proc(le, run_link);
            list_del_init(le);
            p->sched_level = 0;
            p->time_slice = mlfq_quantum(0);
            list_add_before(&mlfq_queue[0], le);
        }
    }
    running->sched_level = 0;
}

static void
mlfq_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (++mlfq_ticks % MLFQ_BOOST == 0)
    {
        mlfq_boost(proc);
    }
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        // 用完了本级的整个时间片：说明是 CPU 密集型，降一级（最低级不再降），让出 CPU
        if (proc->sched_level < MLFQ_LEVELS - 1)
        {
            proc->sched_level++;
        }
        proc->need_resched = 1;
        return;
    }
    // 更高级别的队列里有进程（新到达的进程、被提升的进程）：抢占
    for (uint32_t i = 0; i < proc->sched_level && i < MLFQ_LEVELS; i++)
    {
        if (!list_empty(&mlfq_queue[i]))
        {
            proc->need_resched = 1;
            return;
        }
    }
}

struct sched_class mlfq_sched_class = {
    .name = "MLFQ_scheduler",
    .init = mlfq_init,
    .enqueue = mlfq_enqueue,
    .dequeue = mlfq_dequeue,
    .pick_next = mlfq_pick_next,
    .proc_tick = mlfq_proc_tick,
};
