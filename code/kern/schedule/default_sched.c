#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2414099
/*
Round Robin（时间片轮转）调度类。运行队列 rq->run_list 是一个带头结点的双向循环链表，按 FIFO 组织可运行进程：
  - 入队放在队尾（头结点之前），选择时取队首（头结点之后），所以先来的先运行；
  - 每个进程一次最多连续运行 rq->max_time_slice 个时钟节拍，时间片用完置 need_resched，
    schedule() 把它放回队尾、换下一个进程，从而让所有可运行进程轮流占用 CPU。
正在运行的进程不在队列里：schedule() 选中某个进程后会先把它 dequeue，再在它让出 CPU 时重新 enqueue。
idleproc 不进入运行队列（sched_class_enqueue 已经跳过它），所以这里不必特判 idleproc。
不变量：proc 在队列中 <=> !list_empty(&proc->run_link) 且 proc->rq == rq；rq->proc_num 等于队列中的进程数。
*/

// RR_init - 初始化运行队列：空链表、进程数 0、时间片上限 MAX_TIME_SLICE。
// sched_init 在调用前已经设置了 max_time_slice，但调度类也可能被单独初始化（例如评测用一个清零的 rq 测试本调度类），
// 所以这里自己设置，不依赖调用者。
static void
RR_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

// RR_enqueue - 把 proc 放到运行队列队尾。
// 时间片为 0（刚创建，或者上次已经用完）或者超过上限（被异常修改）时，补满为 max_time_slice；
// 时间片还有剩余（例如进程主动 yield、睡眠后被唤醒）时保留剩余部分，不白送额外的 CPU 时间。
static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&(proc->run_link))); // 重复入队会把同一个节点插两次，破坏链表
    list_add_before(&(rq->run_list), &(proc->run_link)); // 头结点之前就是循环链表的队尾
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

// RR_dequeue - 把 proc 从运行队列中摘下。
// 用 list_del_init 而不是 list_del：摘下后节点重新自指，list_empty(&proc->run_link) 为真，下次 enqueue 的断言才成立。
static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq); // 只能摘本队列中的进程
    list_del_init(&(proc->run_link));
    rq->proc_num--;
}

// RR_pick_next - 返回队首进程（不摘下，由 schedule 随后调用 dequeue）；队列为空返回 NULL，schedule 会改用 idleproc。
static struct proc_struct *
RR_pick_next(struct run_queue *rq)
{
    list_entry_t *le = list_next(&(rq->run_list));
    if (le == &(rq->run_list)) // 头结点的下一个还是头结点：空队列
    {
        return NULL;
    }
    return le2proc(le, run_link); // 由 run_link 节点反推出所在的 proc_struct
}

// RR_proc_tick - 每个时钟节拍由 sched_class_proc_tick 对 current 调用一次：扣减时间片，扣完置 need_resched。
// 这里只做标记，不直接切换：真正的 schedule() 在 trap 返回用户态前或 cpu_idle 中执行。
// time_slice 已经是 0 时不再减成负数，但仍然置 need_resched（例如时间片被设为 0 的进程，下一个节拍就应让出）。
static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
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

// default_sched_class - 把上面五个函数登记成一个调度类；sched_init 通过 sched_class 指针调用它们。
// name 必须是 "RR_scheduler"（评测的 test_lab6_rr_scheduler 会检查）。
struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
