# T2 Round Robin 调度算法：最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。

[PROMPT]

在 `code/kern/schedule/default_sched.c` 中标有 `//lab6 function2 YOUR CODE` 的位置，实现时间片轮转（Round Robin）调度类：`RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick` 五个函数，并定义 `struct sched_class default_sched_class` 把它们接入调度框架。直接修改真实文件，保留标记并把 `YOUR CODE` 换成学号 `2414099`，不要修改 `sched.c` 的框架函数和评测文件。输出每个接口的实现思路、关键链表操作和边界情况的处理，并说明如何验证（`make grade` 与 `priority` 程序）。

[RELY]

以下来自框架导入提交 `cbe8b77`。`code/kern/schedule/sched.h`：
```c
#define MAX_TIME_SLICE 5

struct sched_class
{
    // the name of sched_class
    const char *name;
    // Init the run queue
    void (*init)(struct run_queue *rq);
    // put the proc into runqueue, and this function must be called with rq_lock
    void (*enqueue)(struct run_queue *rq, struct proc_struct *proc);
    // get the proc out runqueue, and this function must be called with rq_lock
    void (*dequeue)(struct run_queue *rq, struct proc_struct *proc);
    // choose the next runnable task
    struct proc_struct *(*pick_next)(struct run_queue *rq);
    // dealer of the time-tick
    void (*proc_tick)(struct run_queue *rq, struct proc_struct *proc);
};

struct run_queue
{
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    // For lab6 only
    skew_heap_entry_t *lab6_run_pool;
};
```

`code/kern/process/proc.h`（只列调度相关字段）：
```c
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct run_queue *rq;                   // running queue contains Process
    list_entry_t run_link;                  // the entry linked in run queue
    int time_slice;                         // time slice for occupying the CPU
#define le2proc(le, member) \
    to_struct((le), struct proc_struct, member)
```

`code/libs/list.h`（带头结点的双向循环链表）：
```c
static inline void list_init(list_entry_t *elm) __attribute__((always_inline));
static inline void list_add_before(list_entry_t *listelm, list_entry_t *elm) __attribute__((always_inline));
static inline void list_del_init(list_entry_t *listelm) __attribute__((always_inline));
static inline bool list_empty(list_entry_t *list) __attribute__((always_inline));
static inline list_entry_t *list_next(list_entry_t *listelm) __attribute__((always_inline));
```

`code/kern/schedule/sched.c` 中调用调度类的框架函数：
```c
static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}
```

集成约定：
- `alloc_proc` 已把 `run_link` 初始化为自指、`time_slice = 0`、`rq = NULL`。
- `schedule()` 的流程是：`current` 仍为 RUNNABLE 时先 `enqueue(current)`，再 `pick_next`，选中的进程立即 `dequeue`，所以正在运行的进程不在队列中。
- `wakeup_proc` 只对 `proc != current` 的进程入队。
- 评测 `tools/test_lab6.c` 用一个 `memset` 清零的 `run_queue` 调用 `init`，要求之后 `proc_num == 0` 且 `max_time_slice == MAX_TIME_SLICE`。它要求对 `time_slice == 0` 的进程 `enqueue` 后 `time_slice == MAX_TIME_SLICE`，`proc_tick` 把 1 减到 0 并置 `need_resched`，还要求 `name` 等于 `"RR_scheduler"`。

[GUARANTEE]

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;
```

[SPECIFICATION]

1. `RR_init`
   - Pre-Condition：`rq` 指向可写的 `run_queue`，内容可能全为 0。
   - Post-Condition：`run_list` 为空链表，`proc_num == 0`，`max_time_slice == MAX_TIME_SLICE`（自己设置，不依赖调用者）。

2. `RR_enqueue`
   - Pre-Condition：`proc` 不在任何运行队列中（`list_empty(&proc->run_link)`），`proc != idleproc`。
   - Post-Condition：`proc` 位于队尾（`list_add_before(&rq->run_list, ...)`），`proc->rq == rq`，`proc_num` 加 1。
   - Case 1：`time_slice <= 0`（新进程或时间片已用完）：补满为 `rq->max_time_slice`。
   - Case 2：`time_slice > max_time_slice`（被异常修改）：截为 `max_time_slice`。
   - Case 3：`0 < time_slice <= max_time_slice`（主动让出或睡醒的进程）：保留剩余时间片。
   - Requirements：用 `assert` 拒绝重复入队。

3. `RR_dequeue`
   - Pre-Condition：`proc` 在本队列中。
   - Post-Condition：用 `list_del_init` 摘下，摘下后 `run_link` 自指；`proc_num` 减 1。
   - Requirements：用 `assert` 检查 `proc` 确实在队列中且 `proc->rq == rq`。

4. `RR_pick_next`
   - Post-Condition：队列非空时返回队首进程（`le2proc(list_next(&rq->run_list), run_link)`），不从队列摘下；队列为空返回 NULL。

5. `RR_proc_tick`
   - Post-Condition：`time_slice > 0` 时减 1；减到 0（或本来就是 0）时置 `proc->need_resched = 1`。不直接调用 `schedule()`。

6. `default_sched_class`
   - Post-Condition：`name = "RR_scheduler"`，五个函数指针分别指向上面的实现。
   - Requirements：最终 `make` 无警告，`make grade` 中 RR Scheduler 一项通过；`make SCHED=rr` 下运行 `priority`，各子进程的 acc 大致相等。
