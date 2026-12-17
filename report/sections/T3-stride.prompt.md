# T3 Stride Scheduling 调度算法：最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。

[PROMPT]

在 `code/kern/schedule/default_sched_stride.c` 中标有 `//lab6 function3 YOUR CODE` 的位置，实现 Stride Scheduling 调度类：比较函数 `proc_stride_comp_f` 和 `stride_init`、`stride_enqueue`、`stride_dequeue`、`stride_pick_next`、`stride_proc_tick`，并定义 `struct sched_class stride_sched_class`。

调度规则：每个可运行进程有一个 stride（`proc->lab6_stride`）。每次被选中运行时，它的 stride 增加步长 `BIG_STRIDE / priority`。调度器总是选择 stride 最小的进程，使长期来看各进程被选中的次数与优先级成正比。可运行进程放在斜堆 `rq->lab6_run_pool` 中，按 stride 组成小根堆。

同时修改 `code/kern/schedule/sched.c` 的 `sched_init()`，让编译时可以选择调度类：默认使用 `stride_sched_class`，`make SCHED=rr` 时使用 `default_sched_class`。

直接修改真实文件，保留标记并把 `YOUR CODE` 换成学号 `2411264`，不要修改评测文件。输出以下内容：
- 每个接口的实现；
- `BIG_STRIDE` 的取值理由，以及 stride 溢出的处理；
- 为什么长期看时间片数与优先级成正比；
- 验证方法（`make grade`、`priority` 程序）。

[RELY]

以下来自框架导入提交 `cbe8b77`。`code/libs/skew_heap.h`：
```c
struct skew_heap_entry {
     struct skew_heap_entry *parent, *left, *right;
};

typedef struct skew_heap_entry skew_heap_entry_t;

typedef int(*compare_f)(void *a, void *b);

static inline void skew_heap_init(skew_heap_entry_t *a) __attribute__((always_inline));
static inline skew_heap_entry_t *skew_heap_insert(
     skew_heap_entry_t *a, skew_heap_entry_t *b,
     compare_f comp) __attribute__((always_inline));
static inline skew_heap_entry_t *skew_heap_remove(
     skew_heap_entry_t *a, skew_heap_entry_t *b,
     compare_f comp) __attribute__((always_inline));
```
`skew_heap_merge` 中判断堆序的写法是 `if (comp(a, b) == -1)`；`skew_heap_insert`/`skew_heap_remove` 返回新的堆顶，空堆用 NULL 表示。

`code/kern/schedule/sched.h`：
```c
#define MAX_TIME_SLICE 5

struct run_queue
{
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    // For lab6 only
    skew_heap_entry_t *lab6_run_pool;
};
```
`struct sched_class` 的定义同功能模块二。

`code/kern/process/proc.h`（只列调度相关字段）：
```c
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct run_queue *rq;                   // running queue contains Process
    int time_slice;                         // time slice for occupying the CPU
    skew_heap_entry_t lab6_run_pool;        // For lab6 only: the entry in the run pool
    uint32_t lab6_stride;                   // For lab6 only: the current stride of the process
    uint32_t lab6_priority;                 // For lab6 only: the priority of process, set by lab6_set_priority(uint32_t)
#define le2proc(le, member) \
    to_struct((le), struct proc_struct, member)
```

`code/kern/schedule/sched.c`：
```c
void sched_init(void)
{
    list_init(&timer_list);

    sched_class = &default_sched_class;

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}
```

集成约定：
- `schedule()` 先 `enqueue(current)`（若仍可运行），再 `pick_next`，选中的进程随后 `dequeue`。
- `alloc_proc` 把 `lab6_stride`、`lab6_priority`、`time_slice` 初始化为 0，`lab6_run_pool` 初始化为空节点。
- 用户程序通过 `lab6_set_priority` 设置优先级，0 会被改成 1。
- 评测 `tools/test_lab6.c` 会构造 priority 为 1、2 的进程，检查：
  - `pick_next` 返回 stride 最小者，并在选中后增加步长；
  - 空队列时返回 NULL；
  - `name` 等于 `"stride_scheduler"`。

[GUARANTEE]

```c
#define BIG_STRIDE /* 由你确定并说明理由 */
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class stride_sched_class;
void sched_init(void);   // 改为按编译选项 SCHED_CLASS 选择调度类
```

[SPECIFICATION]

1. `BIG_STRIDE` 与 `proc_stride_comp_f`
   - Post-Condition：`proc_stride_comp_f` 比较两个进程的 `lab6_stride`。a 更小时返回 -1，相等时返回 0，更大时返回 1，必须严格返回这三个值，因为斜堆只认 -1。
   - Case 1（溢出）：stride 是 `uint32_t`，会回绕。比较时用 `(int32_t)(a - b)` 的符号，不直接比较大小。
   - Requirements：`BIG_STRIDE` 取 `0x7FFFFFFF`。可运行进程间的 stride 之差不超过最大步长 `BIG_STRIDE / 1`，差值落在 `int32_t` 的正数范围内，带符号比较始终正确。

2. `stride_init`
   - Post-Condition：`run_list` 初始化，`lab6_run_pool = NULL`，`proc_num = 0`，`max_time_slice = MAX_TIME_SLICE`。

3. `stride_enqueue`
   - Pre-Condition：`proc` 不在堆中。
   - Post-Condition：`proc` 插入斜堆（更新 `rq->lab6_run_pool` 为返回的新堆顶），`proc->rq = rq`，`proc_num` 加 1；时间片 ≤ 0 或超过上限时补满为 `max_time_slice`，在合法范围内时保留。
   - Case 1（新进程或久睡的进程）：维护一个“当前虚拟时间”，即最近一次选中的进程在加步长之前的 stride。入队进程的 stride 落后于它时（用带符号差值判断），抬到这个值，避免长期落后的进程连续独占 CPU，也保证 stride 差值不超出 `int32_t` 的范围。

4. `stride_dequeue`
   - Pre-Condition：`proc` 在本队列的堆中。
   - Post-Condition：用 `skew_heap_remove` 摘下，更新堆顶，再 `skew_heap_init` 清空节点；`proc_num` 减 1。用 `assert` 检查 `proc->rq == rq` 且 `proc_num > 0`。

5. `stride_pick_next`
   - Post-Condition：堆为空时返回 NULL。否则返回堆顶进程，并把它的 `lab6_stride` 加上 `BIG_STRIDE / priority`。
   - Case 1：`lab6_priority == 0` 时按 1 处理，不能除零。
   - Requirements：只返回不摘下，摘下由 `schedule()` 随后调用的 `dequeue` 完成。

6. `stride_proc_tick`
   - Post-Condition：`time_slice > 0` 时减 1，为 0 时置 `need_resched = 1`。

7. `stride_sched_class` 与 `sched_init`
   - Post-Condition：`name = "stride_scheduler"`。`sched_init` 用宏 `SCHED_CLASS` 选择调度类，未定义时用 `default_sched_class`；Makefile 默认传入 `stride_sched_class`，`make SCHED=rr` 时传入 `default_sched_class`。
   - Requirements：`make` 无警告，`make grade` 两个调度类的测例都通过。`priority` 程序中各子进程的 acc 应随优先级 1～5 单调增加，运行时间越长，越接近 1:2:3:4:5。
