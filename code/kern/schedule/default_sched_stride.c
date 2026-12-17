#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>
#include <stdio.h>

//lab6 function3 2411264
/*
Stride Scheduling 调度类。
规则：每个可运行进程有一个“行程” stride（proc->lab6_stride），每次被选中运行，stride 增加一个“步长”
pass = BIG_STRIDE / priority；调度器总是选 stride 最小的进程。优先级越高，步长越小，stride 涨得越慢，
被选中的次数就越多。长期来看，各进程被选中的次数与 priority 成正比。
数据结构：可运行进程放在斜堆 rq->lab6_run_pool 中（按 stride 的小根堆），插入、删除 O(log n)，取最小 O(1)。
lab6_run_pool 是堆顶指针，NULL 表示空堆；每个进程通过 proc->lab6_run_pool 节点挂在堆里。
rq->run_list 链表本调度类不用，但仍初始化，保持运行队列结构的完整。
*/

/*
BIG_STRIDE 与溢出：stride 是 32 位无符号数，会一直增加，迟早回绕。比较两个 stride 时不直接比大小，
而是看差值 (int32_t)(a - b) 的符号。只要任意两个可运行进程的 stride 之差始终小于 2^31，这样比较就仍然正确。
Stride 调度保证：可运行进程之间的 stride 之差不超过最大步长 BIG_STRIDE / 1 = BIG_STRIDE
（被选中的总是最小者，它加上一个步长后最多领先其他进程一个步长）。
所以取 BIG_STRIDE = 2^31 - 1，差值落在 int32_t 的正数范围内。
*/
#define BIG_STRIDE 0x7FFFFFFF

/*
上面的保证只对“一直在竞争的进程”成立。新创建的进程 stride 为 0，长时间睡眠的进程 stride 停在过去，
如果系统已经运行很久，它们和其他进程的差值可能超过 2^31，比较就会出错；即使不超过，它们也会凭着很小的 stride
连续独占 CPU，直到追上别人。所以记录一个“当前虚拟时间” stride_pass：最近一次被选中的进程在加步长之前的 stride
（也就是当时全体可运行进程中的最小 stride）。进程入队时，若它的 stride 落后于 stride_pass，就把它抬到 stride_pass，
相当于从“现在”开始和大家竞争（Waldspurger 论文中新进程以 global_pass 加入的做法）。
*/
static uint32_t stride_pass;

/*
proc_stride_comp_f - 斜堆的比较函数：a 的 stride 小于 b 返回 -1，相等返回 0，大于返回 1。
skew_heap_merge 只认 -1（“a 应该在上面”），所以必须严格返回 -1/0/1。
*/
static int
proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *p = le2proc(a, lab6_run_pool);
    struct proc_struct *q = le2proc(b, lab6_run_pool);
    int32_t c = (int32_t)(p->lab6_stride - q->lab6_stride); // 用差值的符号比较，容忍 32 位回绕
    if (c > 0)
        return 1;
    else if (c == 0)
        return 0;
    else
        return -1;
}

// stride_init - 初始化运行队列：链表置空、斜堆为空、进程数 0、时间片上限 MAX_TIME_SLICE
// （与 RR_init 一样自己设置 max_time_slice，不依赖调用者）。
static void
stride_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    stride_pass = 0;
}

// stride_enqueue - 把 proc 插入斜堆。时间片规则与 RR 相同：为 0 或超过上限时补满，否则保留剩余部分。
// skew_heap_insert 会先把 proc 的节点清空再合并，所以节点不能已经在堆里（调用者保证：只有不在队列中的进程才会入队）。
static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    if ((int32_t)(proc->lab6_stride - stride_pass) < 0)
    {
        proc->lab6_stride = stride_pass; // 落后于当前虚拟时间（新进程、久睡的进程）：从“现在”开始竞争
    }
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &(proc->lab6_run_pool), proc_stride_comp_f);
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

// stride_dequeue - 把 proc 从斜堆中删除（可以是堆中任意节点，skew_heap_remove 靠 parent 指针定位）。
// 删除后把节点清空，避免残留的 parent/left/right 指向堆中其他节点。
static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &(proc->lab6_run_pool), proc_stride_comp_f);
    skew_heap_init(&(proc->lab6_run_pool));
    rq->proc_num--;
}

/*
stride_pick_next - 选 stride 最小的进程（斜堆堆顶），并把它的 stride 加上步长 BIG_STRIDE / priority。
priority 为 0（从未设置过）时按 1 处理，既避免除零，也让它拿到最大的步长（最低的优先级）。
返回的进程仍在堆中，schedule() 随后会调用 dequeue 把它摘下；摘下时用的是节点自身的 parent 指针，
所以这里先改 stride、再摘下不会出错（它马上离开堆，不会破坏堆序）。队列为空返回 NULL。
*/
static struct proc_struct *
stride_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
    {
        return NULL;
    }
    struct proc_struct *p = le2proc(rq->lab6_run_pool, lab6_run_pool);
    uint32_t priority = (p->lab6_priority == 0) ? 1 : p->lab6_priority;
    stride_pass = p->lab6_stride;            // 堆顶就是当前最小 stride，作为虚拟时间
    p->lab6_stride += BIG_STRIDE / priority;
    return p;
}

// stride_proc_tick - 与 RR 相同：每个时钟节拍扣减 current 的时间片，扣完置 need_resched。
static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

// stride_sched_class - name 必须是 "stride_scheduler"（评测的 test_lab6_stride_scheduler 会检查）。
struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
