## 功能模块一：调度器框架准备、代码更新与理解

**负责人：** 2411264-张远（openfar）（任务一、任务二）；2413074-刘昀皓（nagilix）（任务三）

### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/process/proc.c（任务一）
static struct proc_struct *alloc_proc(void);      // 更新：初始化调度字段
// kern/trap/trap.c（任务二）
void interrupt_handler(struct trapframe *tf);     // 更新：IRQ_S_TIMER 分支
```

**功能说明：**

lab6 在 `struct proc_struct` 中新增了 6 个调度字段：所属运行队列 `rq`、链表节点 `run_link`、剩余时间片 `time_slice`、斜堆节点 `lab6_run_pool`、`lab6_stride` 和 `lab6_priority`。调度框架也改成通过调度类 `sched_class` 维护运行队列。补回 lab2～lab5 的代码之后，有两个地方要跟着更新：

- 新进程的调度字段必须有确定的初值。调度类入队、出队时直接读写这些字段，不能留下 `kmalloc` 返回的旧数据。
- 时钟中断要把每个节拍交给调度框架，时间片的计算由调度类完成。

**1. `alloc_proc`：调度字段的初值。** 前序实验对其他字段的初始化原样保留，在函数末尾加上：

| 字段 | 初值 | 理由 |
|---|---|---|
| `rq` | `NULL` | 还不属于任何运行队列，入队时由调度类设置 |
| `run_link` | `list_init` 自指 | 自指表示“不在链表中”。RR 的 `enqueue` 用 `list_empty` 断言防止重复入队，`dequeue` 用 `list_del_init` 恢复自指，三处约定一致 |
| `time_slice` | 0 | 表示“还没分配”。各调度类入队时遇到 0 就补满为 `max_time_slice` |
| `lab6_run_pool` | `skew_heap_init` | 斜堆节点的 `parent/left/right` 全部置空。`skew_heap_insert` 虽然也会清空节点，但出队、比较时都会读这些指针，不能留下野指针 |
| `lab6_stride` | 0 | 新进程从起点开始竞争。Stride 入队时还会把落后的 stride 抬到当前“虚拟时间”，见功能模块三 |
| `lab6_priority` | 0 | 表示“没设置过”。Stride 计算步长时按 1 处理，与框架的 `lab6_set_priority` 把 0 当作 1 一致 |

`alloc_proc` 不能把进程放进运行队列。这时内核栈、地址空间、trapframe 都还没准备好，pid 也没分配。被调度器选中就会从一个空的 `context` 开始执行。入队统一由 `do_fork` 末尾的 `wakeup_proc` 完成：它把状态设为 `PROC_RUNNABLE`，再调用 `sched_class_enqueue`。

**2. `interrupt_handler`：把时钟节拍交给调度类。** lab5 在 `IRQ_S_TIMER` 分支里“每 `TICK_NUM`（100）次置一次 `current->need_resched`”，相当于在中断处理函数里写死了一个 100 tick 的时间片。lab6 把这件事交给调度类，分支改成：

```c
        case IRQ_S_TIMER:
            clock_set_next_event();   // 预约下一次时钟中断（OpenSBI 一次只能设一个事件）
            ticks++;
            if (current != NULL) {
                sched_class_proc_tick(current);
            }
            break;
```

`sched_class_proc_tick` 是框架在 `sched.c` 中提供的统一入口：

- 普通进程：调用当前调度类的 `proc_tick`。RR、Stride 在里面把 `time_slice` 减 1，减到 0 就置 `need_resched`。
- `idleproc`：直接置 `need_resched`，有进程可运行时尽快切走。

中断处理函数本身不知道用的是哪种调度算法，只负责“记一个节拍”。真正的切换仍然推迟到 `trap()` 返回用户态之前，或者 `cpu_idle()` 的循环里，在那里调用 `schedule()`。`current == NULL` 说明 `proc_init()` 还没完成，这时只维护时钟，不访问进程字段。其他中断原因的分支保持 lab3 的写法不变。

两处修改完成后，进程从创建、入队、按时间片被抢占到重新入队的全过程都经过调度类的接口。任务三结合流程图分析了这条路径。

### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

<!-- include:T1-proc-trap-update.prompt.md -->

### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

#### 第一次迭代：先用 lab5 的时钟中断处理验证框架

**遇到的问题：**

- 问题 1：T0 补回 lab5 代码之后，`alloc_proc` 和时钟中断都还是 lab5 的版本。这时用一个临时的 FIFO 调度类（只在本地副本中使用，不检查 `run_link`）运行 `priority`。5 个子进程都能跑完，但 CPU 分配极不均匀：输出 `sched result: 1 1 0 0 0`，前两个子进程的 acc 约为 2 384 000，后三个只有 4 000～28 000。原因是 lab5 的时钟中断“每 100 个 tick 才让出一次”。`priority` 只运行约 2 秒（200 个 tick），总共只切换两次左右，调度类的 `proc_tick` 根本没有被调用，`time_slice` 形同虚设。
- 问题 2：`lab6_priority` 的初值有两种选择，0 或 1。框架的 `lab6_set_priority` 把 0 当作 1，测例 `test_lab6_stride_scheduler` 也会构造 priority 为 1、2 的进程。如果调度类里不处理 0，`BIG_STRIDE / priority` 会除零。

**问题解决策略：**

- 针对问题 1：在提示词中明确要求“删除每 `TICK_NUM` 次置 `need_resched` 的写法，每个节拍调用 `sched_class_proc_tick(current)`，不在中断处理函数中判断时间片”，并在 [RELY] 中给出 lab5 修改前的分支和 `sched_class_proc_tick` 的实现。
- 针对问题 2：初值保留 0，含义是“未设置”，在 [SPECIFICATION] Case 2 中写明“由调度类按 1 处理”。除零的防护放在 Stride 的 `pick_next` 里（功能模块三），不依赖 `alloc_proc` 的初值。

#### 第二次迭代：接入 RR/Stride 后的验证

**最终结果：**

经过 2 次迭代，该模块最终：
- ✅ 编译通过（零警告）
- ✅ `make grade` 60/60（与功能模块二、三一起验证）
- ✅ RR 下 `priority` 的 5 个子进程 acc 分别为 980 000、968 000、976 000、964 000、984 000，`sched result: 1 1 1 1 1`，时间片轮转生效

**关键改进点总结：**

1. 在 [RELY] 中给出修改前的 lab5 分支，让 AI 明确知道要删除的是哪一段，而不是在原逻辑上再叠加一次 `proc_tick`。
2. 在 [SPECIFICATION] 中写明“不在 `alloc_proc` 中入队”，以及 `run_link` 自指与 RR 断言之间的约定。
