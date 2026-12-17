#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

/*
【lab6 T6 Challenge 2 2414099】简化版 Linux CFS（Completely Fair Scheduler），由 make SCHED=cfs 选择。

核心思想：理想情况下，n 个可运行进程应当“同时”各以 w_i / Σw 的速度运行。CFS 给每个进程记一个虚拟运行时间
vruntime：进程实际运行 Δt，vruntime 就增加 Δt × NICE_0_LOAD / w（权重越大涨得越慢），调度器总是选 vruntime
最小的进程，也就是“相对于自己应得的份额，落后最多”的进程。长期看，各进程的实际 CPU 时间与权重成正比。

与 Linux 的对应与简化（报告中详细说明）：
  - 运行队列：Linux 用红黑树按 vruntime 排序并缓存最左节点；这里复用框架的斜堆 rq->lab6_run_pool，堆顶即最小者。
  - 权重：Linux 由 nice 值查表 sched_prio_to_weight（nice 每差 1 权重约差 1.25 倍）；ucore 的 lab6_priority
    语义是“份额与 priority 成正比”（与 Stride 一致），所以取 weight = NICE_0_LOAD × priority（priority 为 0 按 1）。
  - 时间：Linux 以纳秒精确记账；ucore 只有 10 ms 的时钟节拍，这里每个节拍给当前进程记 TICK_NS 纳秒。
  - 时间片：Linux 的调度周期 sched_period = max(sched_latency, nr_running × min_granularity)，进程的理想运行时间
    = period × w / Σw；这里取 latency = 10 tick、min_granularity = 1 tick，并保证至少运行 1 个 tick。
  - 新进程（START_DEBIT）放在 min_vruntime + 一个虚拟时间片之后，避免 fork 出的大量进程挤占已有进程；
    睡醒的进程（GENTLE_FAIR_SLEEPERS）最多补偿 latency / 2，既照顾交互进程，又不能凭长睡独占 CPU。
  - 唤醒抢占：被唤醒的进程 vruntime 比当前进程小超过 WAKEUP_GRAN 时，让当前进程让出 CPU。
  - 没有实现组调度、多核负载均衡、带宽控制，也没有 Linux 6.6 之后的 EEVDF。
*/

#define NICE_0_LOAD 1024ULL
#define TICK_NS 10000000ULL           // 一个时钟节拍 10 ms（kern/driver/clock.c：timebase = 100000，时钟 10 MHz）
#define SCHED_LATENCY_TICKS 10        // 调度周期的目标长度（Linux 默认 6 ms，这里按 ucore 的节拍放大）
#define SCHED_MIN_GRAN_TICKS 1        // 每个进程一次至少运行 1 个节拍
#define WAKEUP_GRAN_NS TICK_NS        // 唤醒抢占的门槛

static uint64_t min_vruntime; // 单调不减的“队列虚拟时间”，新进程和睡醒的进程以它为基准放置
static uint64_t cfs_load;     // 队列中所有进程的权重之和（不含正在运行的进程，它不在队列里）

static uint64_t
cfs_weight(struct proc_struct *p)
{
    return NICE_0_LOAD * (p->lab6_priority == 0 ? 1 : p->lab6_priority);
}

// vruntime 是 64 位无符号数，用差值的符号比较（与 Stride 相同的思路），容忍回绕
static inline int64_t
vdiff(uint64_t a, uint64_t b)
{
    return (int64_t)(a - b);
}

static int
cfs_comp_f(void *a, void *b)
{
    int64_t c = vdiff(le2proc(a, lab6_run_pool)->cfs_vruntime, le2proc(b, lab6_run_pool)->cfs_vruntime);
    return c < 0 ? -1 : (c == 0 ? 0 : 1); // 斜堆只认 -1，必须严格返回 -1/0/1
}

static struct proc_struct *
cfs_leftmost(struct run_queue *rq)
{
    return rq->lab6_run_pool == NULL ? NULL : le2proc(rq->lab6_run_pool, lab6_run_pool);
}

// 调度周期（纳秒）：nr 个进程时 max(latency, nr × min_granularity)
static uint64_t
cfs_period(unsigned int nr)
{
    uint64_t t = (nr > SCHED_LATENCY_TICKS / SCHED_MIN_GRAN_TICKS) ? nr * SCHED_MIN_GRAN_TICKS : SCHED_LATENCY_TICKS;
    return t * TICK_NS;
}

// 一个权重为 w 的进程在总权重 load（含它自己）下的虚拟时间片：period × w / load 折算成 vruntime，即 period × NICE_0 / load
static uint64_t
cfs_vslice(unsigned int nr, uint64_t load)
{
    return cfs_period(nr) * NICE_0_LOAD / load;
}

// 队列的总权重要包含正在运行的进程（Linux 的 cfs_rq->load 包含 curr）。ucore 中正在运行的进程不在堆里，
// 所以在 enqueue（由 wakeup_proc 调用时）中要把仍在运行的 current 的权重加回来。
// wakeup_proc 入队时 current 一定不在队列里：schedule() 关中断执行，它的 enqueue(current) 和 dequeue 之间不会发生唤醒
static uint64_t
cfs_total_load(void)
{
    if (current != NULL && current != idleproc && current->state == PROC_RUNNABLE)
    {
        return cfs_load + cfs_weight(current);
    }
    return cfs_load;
}

// 更新 min_vruntime = max(min_vruntime, min(curr, leftmost))，保证单调不减（Linux 的 update_min_vruntime）
static void
cfs_update_min_vruntime(struct run_queue *rq, struct proc_struct *curr)
{
    struct proc_struct *left = cfs_leftmost(rq);
    uint64_t v;
    if (curr != NULL)
        v = (left != NULL && vdiff(left->cfs_vruntime, curr->cfs_vruntime) < 0) ? left->cfs_vruntime : curr->cfs_vruntime;
    else if (left != NULL)
        v = left->cfs_vruntime;
    else
        return;
    if (vdiff(v, min_vruntime) > 0)
        min_vruntime = v;
}

static void
cfs_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    min_vruntime = 0;
    cfs_load = 0;
}

/*
cfs_enqueue - 按进程来源放置 vruntime，然后插入斜堆：
  1. proc == current：被抢占或主动 yield，仍处在竞争中，vruntime 保持不变；
  2. proc->runs == 0：新进程（START_DEBIT），放在 min_vruntime + 一个虚拟时间片，先让已有进程跑完这一轮；
  3. 其他：睡醒的进程，最多比 min_vruntime 少 latency / 2（GENTLE_FAIR_SLEEPERS），
     并且如果它的 vruntime 比当前进程小得多，让当前进程让出 CPU（唤醒抢占）。
*/
static void
cfs_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    uint64_t w = cfs_weight(proc);
    if (proc != current)
    {
        uint64_t v;
        if (proc->runs == 0)
        {
            v = min_vruntime + cfs_vslice(rq->proc_num + 2, cfs_total_load() + w); // 进程数也算上它和 current
        }
        else
        {
            v = min_vruntime - (uint64_t)SCHED_LATENCY_TICKS * TICK_NS / 2;
        }
        if (vdiff(proc->cfs_vruntime, v) < 0)
        {
            proc->cfs_vruntime = v; // 只往前拉，不往回退：本来就领先的进程保持原值
        }
        if (proc->runs > 0 && current != NULL && current != idleproc &&
            vdiff(current->cfs_vruntime, proc->cfs_vruntime) > (int64_t)WAKEUP_GRAN_NS)
        {
            current->need_resched = 1;
        }
    }
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &(proc->lab6_run_pool), cfs_comp_f);
    proc->rq = rq;
    rq->proc_num++;
    cfs_load += w;
}

static void
cfs_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &(proc->lab6_run_pool), cfs_comp_f);
    skew_heap_init(&(proc->lab6_run_pool));
    rq->proc_num--;
    cfs_load -= cfs_weight(proc); // 进程在队列中时优先级不会变（只有正在运行的进程能改自己的优先级）
}

// 选 vruntime 最小的进程，并按权重分配本轮的时间片（理想运行时间 period × w / Σw，至少 1 个节拍）
static struct proc_struct *
cfs_pick_next(struct run_queue *rq)
{
    struct proc_struct *p = cfs_leftmost(rq);
    if (p == NULL)
    {
        return NULL;
    }
    cfs_update_min_vruntime(rq, NULL);
    uint64_t slice = cfs_period(rq->proc_num) * cfs_weight(p) / cfs_load / TICK_NS;
    p->time_slice = slice < SCHED_MIN_GRAN_TICKS ? SCHED_MIN_GRAN_TICKS : (int)slice;
    return p;
}

/*
cfs_proc_tick - 给当前进程记一个节拍的虚拟时间：Δvruntime = TICK_NS × NICE_0_LOAD / w。
本轮时间片用完，或它的 vruntime 已经领先队列最左的进程一个时间片以上（Linux 的 check_preempt_tick），就让出 CPU。
*/
static void
cfs_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    uint64_t w = cfs_weight(proc);
    proc->cfs_vruntime += TICK_NS * NICE_0_LOAD / w;
    cfs_update_min_vruntime(rq, proc);
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    struct proc_struct *left = cfs_leftmost(rq);
    if (proc->time_slice == 0 ||
        (left != NULL && vdiff(proc->cfs_vruntime, left->cfs_vruntime) > (int64_t)cfs_vslice(rq->proc_num + 1, cfs_load + w)))
    {
        proc->need_resched = 1;
    }
}

struct sched_class cfs_sched_class = {
    .name = "CFS_scheduler",
    .init = cfs_init,
    .enqueue = cfs_enqueue,
    .dequeue = cfs_dequeue,
    .pick_next = cfs_pick_next,
    .proc_tick = cfs_proc_tick,
};
