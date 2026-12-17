# T1 功能模块一任务一、二：最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。两个任务各一段。

## 任务一：更新 alloc_proc

[PROMPT]

在 `code/kern/process/proc.c` 中标有 `//lab6 function1-1 YOUR CODE update alloc_proc` 的位置，更新已经填回的 lab5 版 `alloc_proc()`，初始化 Lab 6 在 `struct proc_struct` 中新增的调度字段，使新建进程进入调度框架前处于确定的初始状态。直接修改真实文件：保留前序实验对其他字段的初始化和学习注释，保留标记并把 `YOUR CODE` 换成学号 `2411264`。输出每个字段的初始值及理由，并说明为什么不能在这里入队。

[RELY]

以下来自框架导入提交 `cbe8b77`。`code/kern/process/proc.h`（省略与本任务无关的字段）：
```c
struct proc_struct
{
    enum proc_state state;                  // Process state
    int pid;                                // Process ID
    int runs;                               // the running times of Proces
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct run_queue *rq;                   // running queue contains Process
    list_entry_t run_link;                  // the entry linked in run queue
    int time_slice;                         // time slice for occupying the CPU
    skew_heap_entry_t lab6_run_pool;        // For lab6 only: the entry in the run pool
    uint32_t lab6_stride;                   // For lab6 only: the current stride of the process
    uint32_t lab6_priority;                 // For lab6 only: the priority of process, set by lab6_set_priority(uint32_t)
};
```

`code/libs/skew_heap.h`、`code/libs/list.h`：
```c
static inline void
skew_heap_init(skew_heap_entry_t *a)
{
     a->left = a->right = a->parent = NULL;
}
static inline void list_init(list_entry_t *elm) __attribute__((always_inline));
```

`code/kern/process/proc.c` 中框架新增的优先级接口：
```c
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
```

集成约定：`do_fork` 在资源准备好后调用 `wakeup_proc(proc)`，由它调用 `sched_class_enqueue` 把进程放进运行队列；RR 的 `enqueue` 会断言 `list_empty(&proc->run_link)`，并在 `time_slice` 为 0 时补满时间片。

[GUARANTEE]

```c
static struct proc_struct *alloc_proc(void);
```

[SPECIFICATION]

1. `alloc_proc`
   - Pre-Condition：`kmalloc` 可能返回 NULL；返回的内存内容不确定。
   - Post-Condition：分配失败返回 NULL；成功时前序实验的字段初始化保持不变，另外 `rq = NULL`，`run_link` 自指（`list_init`），`time_slice = 0`，`lab6_run_pool` 的 `parent/left/right` 全为 NULL（`skew_heap_init`），`lab6_stride = 0`，`lab6_priority = 0`。
   - Case 1：新进程随后被 `wakeup_proc` 入队，RR 的 `list_empty` 断言成立，时间片被补成 `max_time_slice`。
   - Case 2：新进程进入 Stride 的斜堆，节点不带残留指针；`lab6_priority == 0` 由调度类按 1 处理（与 `lab6_set_priority` 一致）。
   - Requirements：不删除、不改写前序实验对其他字段的初始化；字段名与 `struct proc_struct` 的实际定义一致；不在 `alloc_proc` 中调用任何入队函数，进程要等 `do_fork` 完成后才可运行。

## 任务二：更新 interrupt_handler 的时钟中断分支

[PROMPT]

在 `code/kern/trap/trap.c` 中标有 `//lab6 function1-2 YOUR CODE update interrupt_handler` 的位置，更新已经填回的 lab5 版 `interrupt_handler()` 的 `IRQ_S_TIMER` 分支：继续设置下一次时钟事件、递增 `ticks`，并在 `current` 有效时调用 `sched_class_proc_tick(current)`，把时钟节拍交给当前调度类处理。直接修改真实文件，只改这一个分支，保留其他中断原因的处理和学习注释；`YOUR CODE` 换成学号 `2411264`。输出修改前后的差别以及 `need_resched` 何时被处理。

[RELY]

框架导入提交 `cbe8b77`。`code/kern/driver/clock.h`、`code/kern/schedule/sched.h`：
```c
extern volatile size_t ticks;
void clock_set_next_event(void);
void sched_class_proc_tick(struct proc_struct *proc);
```

`code/kern/schedule/sched.c`：
```c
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

lab5 版本的 `IRQ_S_TIMER` 分支（修改前）：
```c
        case IRQ_S_TIMER:
            clock_set_next_event();
            ticks++;
            if (ticks % TICK_NUM == 0 && current != NULL) {
                current->need_resched = 1;
            }
            break;
```

集成约定：`trap()` 在返回用户态前检查 `current->need_resched` 并调用 `schedule()`；`cpu_idle()` 循环中也检查它。`proc_init()` 完成前 `current` 为 NULL。

[GUARANTEE]

```c
void interrupt_handler(struct trapframe *tf);
```

[SPECIFICATION]

1. `interrupt_handler` 的 `IRQ_S_TIMER` 分支
   - Pre-Condition：S 态时钟中断到来，`clock_init()` 已打开 `sie.STIE`。
   - Post-Condition：调用 `clock_set_next_event()` 预约下一次中断，`ticks` 加 1；`current != NULL` 时调用 `sched_class_proc_tick(current)`；不直接调用 `schedule()`，也不在这里判断时间片。
   - Case 1：`current` 是普通进程：由调度类的 `proc_tick` 扣减时间片，扣完置 `need_resched`，`trap()` 返回用户态前切换。
   - Case 2：`current` 是 `idleproc`：`sched_class_proc_tick` 直接置 `need_resched`，`cpu_idle` 下一轮循环进入 `schedule()`。
   - Case 3：`current == NULL`（进程管理尚未初始化）：只维护时钟，不访问进程字段。
   - Requirements：删除 lab5 中“每 `TICK_NUM` 次置 `need_resched`”的写法，避免时间片在两处定义；其他中断原因的分支保持原样；不写死任何具体调度算法。
