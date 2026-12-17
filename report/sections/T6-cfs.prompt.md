# T6 Challenge 2：Linux CFS 调度算法，最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。

[PROMPT]

任务：在 ucore lab6 的调度框架下，参照 Linux CFS（Completely Fair Scheduler）实现一个简化版调度类 `cfs_sched_class`，放在新文件 `code/kern/schedule/sched_cfs.c`，用 `make SCHED=cfs` 选择（沿用功能模块三的开关，默认调度类仍为 Stride）。

核心规则：
- 每个进程维护虚拟运行时间 vruntime，实际运行 Δt 时增加 Δt × NICE_0_LOAD / weight；
- 调度器总是选择 vruntime 最小的进程；
- 时间片按权重在一个调度周期内分配；
- 新进程和睡醒进程的 vruntime 按 Linux 的规则放置，既不饿死别人，也不被饿死。

操作要求：直接修改真实文件，保留现有代码和学习注释；新增字段放在 `struct proc_struct` 末尾，并在 `alloc_proc` 中初始化；新代码标注 `【lab6 T6 Challenge 2】` 和学号 2414099。不要修改 RR、Stride 和 Challenge 1 的调度类，不要修改评测文件。

输出：
- 各接口的实现；
- 参数取值及理由；
- 与 Linux CFS 的对应关系和简化之处；
- 验证方法（`priority` 程序中 CPU 时间与权重的关系，以及 `schedbench` 的指标）。

[RELY]

`code/kern/schedule/sched.h`（框架导入提交 `cbe8b77`）：
```c
#define MAX_TIME_SLICE 5

struct sched_class
{
    const char *name;
    void (*init)(struct run_queue *rq);
    void (*enqueue)(struct run_queue *rq, struct proc_struct *proc);
    void (*dequeue)(struct run_queue *rq, struct proc_struct *proc);
    struct proc_struct *(*pick_next)(struct run_queue *rq);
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

`code/libs/skew_heap.h`（框架导入提交）：
```c
typedef int(*compare_f)(void *a, void *b);
static inline void skew_heap_init(skew_heap_entry_t *a) __attribute__((always_inline));
static inline skew_heap_entry_t *skew_heap_insert(
     skew_heap_entry_t *a, skew_heap_entry_t *b,
     compare_f comp) __attribute__((always_inline));
static inline skew_heap_entry_t *skew_heap_remove(
     skew_heap_entry_t *a, skew_heap_entry_t *b,
     compare_f comp) __attribute__((always_inline));
```
`skew_heap_merge` 用 `comp(a, b) == -1` 判断堆序；insert/remove 返回新的堆顶，空堆为 NULL。

`code/kern/process/proc.h`（框架导入提交，只列相关部分）：
```c
    int runs;                               // the running times of Proces
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct run_queue *rq;                   // running queue contains Process
    int time_slice;                         // time slice for occupying the CPU
    skew_heap_entry_t lab6_run_pool;        // For lab6 only: the entry in the run pool
    uint32_t lab6_priority;                 // For lab6 only: the priority of process, set by lab6_set_priority(uint32_t)
extern struct proc_struct *idleproc, *initproc, *current;
```

集成约定：
- `schedule()` 关中断执行：若 `current` 仍可运行，先 `enqueue(current)`，再 `pick_next`，选中的进程随后 `dequeue`；`runs` 在选中后加 1。所以正在运行的进程不在队列中，`runs == 0` 表示从未运行过。
- `wakeup_proc` 对 `proc != current` 的进程入队，新进程在 `do_fork` 末尾由它入队。
- 时钟中断每 10 ms 一次，`sched_class_proc_tick` 对非 idle 的 `current` 调用 `proc_tick`。
- 优先级语义与 Stride 相同：份额与 `lab6_priority` 成正比，0 按 1 处理。
- 测试程序：`user/priority.c`（5 个子进程，优先级 1～5，2 秒后比较 acc）；`user/schedbench.c`（Challenge 1，输出平均周转、等待、响应时间和调度次数）。

[GUARANTEE]

```c
// kern/process/proc.h：struct proc_struct 末尾
uint64_t cfs_vruntime;
// kern/schedule/sched_cfs.c
static void cfs_init(struct run_queue *rq);
static void cfs_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void cfs_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *cfs_pick_next(struct run_queue *rq);
static void cfs_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class cfs_sched_class;   // name "CFS_scheduler"
// kern/schedule/default_sched.h
extern struct sched_class cfs_sched_class;
```

[SPECIFICATION]

1. 参数与记账
   - `weight = 1024 × max(priority, 1)`；vruntime 以纳秒计，每个节拍给当前进程加 `10 ms × 1024 / weight`。
   - 调度周期 `period = max(latency, nr × min_granularity)`，latency 取 10 个节拍，min_granularity 取 1 个节拍。
   - 维护单调不减的 `min_vruntime`：取当前进程和堆顶两者 vruntime 的较小值，只在它更大时更新。
   - 维护队列总权重。计算时间片和虚拟时间片时，总权重必须包含正在运行的进程（它不在堆中，Linux 的 `cfs_rq->load` 包含它）。
   - vruntime 的比较用 64 位带符号差值，比较函数严格返回 -1/0/1。

2. `cfs_init`：清空堆、链表、进程数，`max_time_slice = MAX_TIME_SLICE`，`min_vruntime = 0`，总权重为 0。

3. `cfs_enqueue`
   - Pre-Condition：`proc` 不在堆中。
   - Post-Condition：按来源放置 vruntime，然后插入斜堆，设置 `proc->rq`，`proc_num`、总权重增加。
   - Case 1：`proc == current`（被抢占或 yield）：vruntime 不变。
   - Case 2：`runs == 0`（新进程，START_DEBIT）：`vruntime = max(vruntime, min_vruntime + vslice)`。`vslice = period × 1024 / (总权重 + w)`，即它在本周期应得时间折算的虚拟时间。
   - Case 3：其他（睡醒的进程，GENTLE_FAIR_SLEEPERS）：`vruntime = max(vruntime, min_vruntime − latency / 2)`，其中 latency 为 10 个节拍。如果它的 vruntime 比当前进程小超过 1 个节拍（唤醒粒度），给当前进程置 `need_resched`（唤醒抢占）。
   - Requirements：只把 vruntime 往前拉，不往回退。

4. `cfs_dequeue`：从斜堆摘下并清空节点，`proc_num`、总权重减少；用 `assert` 检查 `proc->rq == rq`。

5. `cfs_pick_next`
   - Post-Condition：空堆返回 NULL。否则更新 `min_vruntime`，返回堆顶，并设置它本轮的时间片 `period × w / 总权重`（以节拍计，至少 1）。只返回不摘下。

6. `cfs_proc_tick`
   - Post-Condition：给 `proc` 记一个节拍的 vruntime，更新 `min_vruntime`，时间片减 1。时间片用完，或它的 vruntime 领先堆顶超过一个虚拟时间片（Linux 的 `check_preempt_tick`），就置 `need_resched`。

7. 验证
   - `make` 无警告，默认 `make grade` 仍为 60/60。
   - `make SCHED=cfs` 下运行 `priority`：acc 之比接近 1:2:3:4:5。
   - `schedbench` 能完整运行；后到达的低权重作业不能等到其他作业全部结束才第一次运行。
