#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>
#include <clock.h>      // 【lab6 T5】ticks
#include <schedstat.h>  // 【lab6 T5】struct sched_stat

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

/*
【lab6 T5 Challenge 1】sched_timer_wakeup - 每个时钟节拍检查“延迟到达”的进程（do_fork 中进入 WT_TIMER 睡眠），
到点的唤醒并记下到达时刻。只用于构造先后到达的测试负载；遍历 proc_list 是 O(n)，进程很少，开销可以忽略。
在时钟中断中调用，此时已经关中断。
*/
static void
sched_timer_wakeup(void)
{
    list_entry_t *le = &proc_list;
    while ((le = list_next(le)) != &proc_list)
    {
        struct proc_struct *p = le2proc(le, list_link);
        if (p->state == PROC_SLEEPING && p->wait_state == WT_TIMER && (int32_t)(ticks - p->sched_wake) >= 0)
        {
            p->sched_arrive = ticks;
            wakeup_proc(p);
        }
    }
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    sched_timer_wakeup(); // 【lab6 T5】先让到点的进程到达，本节拍的调度判断就能看到它们（例如 SRTF 抢占）
    if (proc != idleproc)
    {
        proc->sched_cpu++; // 【lab6 T5 Challenge 1】这个节拍记在当前进程名下：统计实际占用的 CPU 时间
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

// 【lab6 T3 2411264】调度类由 Makefile 的 SCHED 开关决定（-DSCHED_CLASS=xxx_sched_class），默认 stride_sched_class。
// 没有经过 Makefile 编译时（例如 IDE 单独分析本文件）退回 RR。
#ifndef SCHED_CLASS
#define SCHED_CLASS default_sched_class
#endif
extern struct sched_class SCHED_CLASS;

void sched_init(void)
{
    list_init(&timer_list);

    // 【lab6 T3】完成 Stride 后按指导书切换调度类；框架原来写死的是 sched_class = &default_sched_class（RR）
    sched_class = &SCHED_CLASS;

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}

//wakeup_proc - 把 proc 设为 PROC_RUNNABLE。lab5 框架版本：已经是 RUNNABLE 时只警告不断言，并清零 wait_state（do_wait 睡眠时会设置它）
void wakeup_proc(struct proc_struct *proc)
{
    // 僵尸进程已经死了，不能再被唤醒成可运行（do_exit 之后 PF_EXITING 已置位，do_kill 不会走到这里）
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag); // 修改状态时关中断，避免和调度器同时改
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE; // 让调度器可以选中它
            proc->wait_state = 0;        // 清零等待原因（do_wait 睡眠时设的 WT_CHILD）：它不再处于“等待”中。
                                         // 这也避免了对同一个等待者重复唤醒（do_exit 里靠 wait_state == WT_CHILD 判断）
            // 【lab6 框架】唤醒即交给调度类放进运行队列。current 正在运行，不在队列里，
            // 它要等让出 CPU 时由 schedule() 放回队列，这里跳过，避免重复入队
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else  warn("wakeup runnable process.\n"); // 已经是可运行状态：不重复处理，只警告
    }
    local_intr_restore(intr_flag);
}

//lab4 请补充你在lab4中的代码
//LAB4 function3 2411264
/*
schedule - 选出下一个要运行的进程并切换过去。【lab6 修改】选择策略交给当前调度类 sched_class：
lab4/lab5 的版本自己遍历 proc_list，找 current 之后第一个 PROC_RUNNABLE 的进程，策略写死在框架里。
lab6 框架把“维护可运行进程、选下一个”拆成调度类的接口，wakeup_proc 也改成了“唤醒即入运行队列”，
所以这里必须改用运行队列，否则被唤醒的进程只进队列、永远不会被取出来。lab4 的遍历版本见 lab5 分支的本文件。
1) 清 current->need_resched：这次调度已经在处理“要不要让出 CPU”的请求；
2) current 仍是 PROC_RUNNABLE（时间片用完被抢占，或主动 yield）时，把它放回运行队列，和其他进程一起参与选择；
   current 已经睡眠（do_wait 等）或退出（ZOMBIE）时不入队。idleproc 不进运行队列（sched_class_enqueue 会跳过它）；
3) 由调度类选出下一个进程 next，并把它从运行队列中取出：正在运行的进程不在队列里；
4) 队列为空时运行 idleproc 保底；
5) next->runs++，next 不是 current 时调用 proc_run 切换。
整个过程关中断：修改运行队列和切换期间不能被时钟中断打断。
*/
void schedule(void)
{
    bool intr_flag;
    struct proc_struct *next;
    local_intr_save(intr_flag); // 关中断：修改运行队列和切换期间不能被时钟中断打断
    {
        current->need_resched = 0; // 这次调度已经在处理“要不要让出 CPU”的请求，先清掉标志
        if (current->state == PROC_RUNNABLE)
        {
            sched_class_enqueue(current); // 被抢占或 yield 的进程回到运行队列（idleproc 会被跳过）
        }
        if ((next = sched_class_pick_next()) != NULL)
        {
            sched_class_dequeue(next); // 选中的进程即将运行，从运行队列中取出
        }
        if (next == NULL)
        {
            next = idleproc; // 没有可运行的进程：运行 idleproc
        }
        next->runs++; // 统计这个进程被调度运行的次数
        if (next->sched_first < 0)
        {
            next->sched_first = (int32_t)ticks; // 【lab6 T5 Challenge 1】第一次被调度的时刻，用来算响应时间
        }
        if (next != current)
        {
            proc_run(next); // 切换到 next；等到 current 再次被调度时，才会从这里返回
        }
        // next == current（例如只剩它自己可运行）时什么也不做，继续运行
    }
    local_intr_restore(intr_flag); // 恢复调用 schedule 之前的中断状态
}


/*
【lab6 T5 Challenge 1】调度统计：进程退出时 do_exit 调用 sched_stat_record 把它的统计存进一张小表，
父进程 wait 回收子进程之后仍能用 lab6_sched_stat(pid) 查到（PCB 已被释放，所以必须另存）。
表按环形覆盖最旧的记录，只用于测试程序统计指标，不影响调度本身。
*/
#define SCHED_STAT_MAX 32
static struct sched_stat stat_table[SCHED_STAT_MAX];
static int stat_next;

static void fill_stat(struct proc_struct *proc, struct sched_stat *s, uint32_t finish)
{
    s->pid = proc->pid;
    s->burst = proc->sched_burst;
    s->priority = proc->lab6_priority;
    s->arrive = proc->sched_arrive;
    s->first = proc->sched_first;
    s->finish = finish;
    s->cpu = proc->sched_cpu;
    s->runs = proc->runs;
}

void sched_stat_record(struct proc_struct *proc)
{
    fill_stat(proc, &stat_table[stat_next], (uint32_t)ticks);
    stat_next = (stat_next + 1) % SCHED_STAT_MAX;
}

// sched_stat_query - pid 为 0：当前进程的实时统计（finish 为 0）；否则：查最近一次退出的 pid 号进程的记录。找不到返回 -1。
int sched_stat_query(int pid, struct sched_stat *out)
{
    if (pid == 0)
    {
        fill_stat(current, out, 0);
        return 0;
    }
    for (int k = 1; k <= SCHED_STAT_MAX; k++) // 从最新的记录往回找：pid 会被复用，要取最近的那一条
    {
        int i = (stat_next - k + SCHED_STAT_MAX) % SCHED_STAT_MAX;
        if (stat_table[i].pid == pid && stat_table[i].finish != 0)
        {
            *out = stat_table[i];
            return 0;
        }
    }
    return -1;
}