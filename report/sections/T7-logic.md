# 三、实验整体逻辑分析

**负责人：** 2413074-刘昀皓（nagilix）

## 3.1 本章节的逻辑主线

lab5 实现了用户进程，但“下一个运行谁”的问题只用一个写死在 `schedule()` 中的规则解决：从 `current` 往后找第一个可运行的进程，每 100 个时钟节拍让出一次。lab6 围绕一个问题展开：**怎样把“调度策略”从内核中分离出来，让不同的调度算法可以替换，并比较它们的效果。**

整个实验分三步推进：

1. **建立调度框架**：用调度类 `struct sched_class` 的 5 个接口描述一个调度算法，用运行队列 `struct run_queue` 保存可运行的进程。`sched_init`、`wakeup_proc`、`schedule` 和时钟中断只通过这些接口与算法交互。
2. **实现第一个调度类 Round Robin**：用最简单的链表和时间片轮转验证框架是通的。
3. **实现第二个调度类 Stride 并切换过去**：用斜堆和 stride 按优先级比例分配 CPU。框架不改一行，只换了 `sched_class` 指针，说明分离是成功的。

Challenge 沿着同一条线继续：在不修改框架的前提下再接入 FIFO、SJF、SRTF、PRIO、MLFQ、CFS 共 6 个调度类，并用同一个测试程序定量比较。

## 3.2 功能的逐步实现

<p align="center"><img src="../images/T7-lab-logic.png" width="90%"></p>
<p align="center">图 3-1　lab6 的实现顺序与各阶段的验证方式</p>

| 顺序 | 阶段 | 内容 | 依赖与验证 |
|---|---|---|---|
| 0 | 填回前序代码 | lab2～lab5 的内存管理、中断、进程管理、系统调用、COW。lab6 框架删去了 `proc.c` 中的进程管理函数和 `schedule()`，用三方合并补回，`schedule()` 按调度框架改写 | 所有后续工作的基础。没有调度类时无法链接，用临时调度类验证 `make qemu` |
| 1 | 理解调度框架（功能模块一任务三） | `sched_class` 的 5 个接口，`run_queue` 的链表与斜堆，框架函数怎样调用调度类，调度流程中 `need_resched` 的作用 | 理解题，确定后续实现要遵守的约定：正在运行的进程不在队列中；`pick_next` 只选不摘；`proc_tick` 只置标志 |
| 2 | 接入框架（功能模块一任务一、二） | `alloc_proc` 初始化 6 个调度字段；时钟中断由“每 100 次置 `need_resched`”改为每个节拍调用 `sched_class_proc_tick` | 依赖第 1 步的约定。调度类第一次在每个节拍都被调用 |
| 3 | Round Robin（功能模块二） | 链表队尾入、队首出；时间片为 5 个节拍，用完置 `need_resched` | `make grade` 的 RR 单元测例。`make SCHED=rr` 下 `priority` 的 5 个子进程得到几乎相同的 CPU 时间 |
| 4 | Stride（功能模块三） | 斜堆按 stride 排序，选中后加 `BIG_STRIDE / priority`；处理溢出和优先级 0；`sched_init` 按编译开关选择调度类，默认 Stride | `make grade` 的 Stride 单元测例。`priority` 的 CPU 时间随优先级递增，长时间运行时趋于 1:2:3:4:5 |
| 5 | Challenge 1 | 5 个基本调度类；调度统计、延迟到达等系统调用；`schedbench` 测试程序 | 7 个算法在两种负载下的周转、等待、响应时间和调度次数 |
| 6 | Challenge 2 | 简化版 Linux CFS：vruntime、按权重分配时间片、新进程和睡醒进程的放置、唤醒抢占 | `priority` 运行 2 秒即为 1:2:3:4:5；`schedbench` 中响应时间短 |

这条主线中，每一步只依赖前一步提供的接口：

- 第 2 步让调度类“被调用”；
- 第 3 步用最简单的实现确认调用的时机和约定都对；
- 第 4 步和 Challenge 只是“换一个实现”。

第 3 步之后，框架代码（`schedule()`、`wakeup_proc()`、时钟中断）再也没有改过。新增的调度类都通过 `make SCHED=xxx` 选择，默认的 Stride 始终保持 `make grade` 60/60。

还有一条贯穿全实验的主线：**机制与策略分离**。

- 机制留在框架中：什么时候可以调度（`need_resched` 与 `trap` 返回前）、怎样切换（`proc_run`、`switch_to`）、进程状态怎样变化（`wakeup_proc`、`do_wait`、`do_exit`）。
- 策略交给调度类：选谁、时间片多长、什么时候抢占。

lab2 的 `pmm_manager`（First-Fit、Best-Fit、Buddy）用的是同样的做法，lab6 把它用到了 CPU 调度上。
