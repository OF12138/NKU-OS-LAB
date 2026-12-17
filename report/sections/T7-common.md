# 一、实验目的

**负责人：** 2413074-刘昀皓（nagilix）

1. **理解操作系统的调度管理机制。** 掌握调度时机（时钟中断、进程阻塞与退出）、`need_resched` 标志与 `schedule()` 的关系，以及进程在就绪、运行、阻塞状态之间转换时运行队列的变化。
2. **熟悉 ucore 的调度器框架。** 理解调度类 `struct sched_class` 的 5 个接口和运行队列 `struct run_queue`，掌握“机制与策略分离”的设计：调度框架负责何时调度、怎样切换，调度类负责选择哪个进程。
3. **实现并比较调度算法。** 实现 Round Robin 和 Stride Scheduling，理解时间片轮转和比例份额调度的原理，证明 Stride 的公平性。在 Challenge 中实现 FIFO、SJF、SRTF、PRIO、MLFQ 和 Linux CFS，用周转、等待、响应时间等指标定量比较各算法的适用范围。
4. **继续练习基于提示词的 AI 协作开发。** 用四段式提示词（[PROMPT]/[RELY]/[GUARANTEE]/[SPECIFICATION]）描述每个功能，按 `.handoff/` 的流程分工协作。

---

# 二、实验环境

**负责人：** 2413074-刘昀皓（nagilix）

## 软件与运行环境

全组继续统一使用 **QEMU 4.1.1**（自带 OpenSBI v0.4），编译和评测时都显式指定 `QEMU=$HOME/Environment/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64`。

| 成员 | 宿主系统 | QEMU 版本 | 交叉编译工具链 | 调试器版本 |
| :--- | :--- | :--- | :--- | :--- |
| 2411264-张远 | WSL2 Ubuntu 24.04 | 4.1.1（OpenSBI v0.4） | riscv64-unknown-elf-gcc 15.1.0 | riscv64-unknown-elf-gdb 16.3 |
| 2414099-李云鹏 | WSL2 Ubuntu 22.04 | 4.1.1（OpenSBI v0.4） | SiFive riscv64-unknown-elf-gcc 10.2.0 | riscv64-unknown-elf-gdb 10.1 |
| 2413074-刘昀皓 | WSL2 Ubuntu 24.04 | 4.1.1（OpenSBI v0.4） | riscv64-unknown-elf-gcc 15.1.0 | riscv64-unknown-elf-gdb 16.3 |

编译开关：

- `make SCHED=<名字>` 选择调度类，默认 `stride`：`rr` 对应 RR，`fifo/sjf/srtf/prio/mlfq` 对应 Challenge 1，`cfs` 对应 Challenge 2。切换前要 `make clean`。
- lab5 的写时复制（COW）仍默认开启（`COW ?= 1`）。

## AI 工具与底层模型

为了减少分工中的相互阻塞，本实验的代码和报告初稿由 openfar 的 Claude Code 统一完成。每个任务仍按 `.handoff/` 中的分工，以负责人的身份完成，提交信息中标注负责人。之后各成员用自己的工具对照指导书复核自己负责的部分。

| 成员 | 负责任务 | AI 编程工具 | 底层模型 | 说明 |
| :--- | :--- | :--- | :--- | :--- |
| 2411264-张远 | T0、T1、T3、T5、T8 | Claude Code（终端 Agent） | Claude Opus 5.5 | 框架合并、功能模块一任务一二、Stride、Challenge 1、集成；全部任务的代码与初稿 |
| 2414099-李云鹏 | T2、T6 | Codex（终端 Agent） | gpt-6.1-sol | Round Robin、Challenge 2（CFS）的复核 |
| 2413074-刘昀皓 | T4、T7 | Antigravity（终端 Agent） | Gemini 4 Carbon / Gemini 4 Neon | 调度框架分析、整体逻辑与公共章节的复核 |

---

# 五、测试与验证

**负责人：** 2413074-刘昀皓（nagilix）

## 1. 评测方式

`make grade` 把代码复制到临时目录 `/tmp/lab6_grade`，由 `tools/inject.py` 在 `sched_init()` 末尾注入两个单元测例 `test_lab6_rr_scheduler()` 和 `test_lab6_stride_scheduler()`。这两个测例直接调用 `default_sched_class` 和 `stride_sched_class` 的接口，与当前选用哪个调度类无关。随后编译并运行用户程序 `priority`，`tools/grade.sh` 按下表计分：

| 检查项 | 分值 | 内容 |
|---|---:|---|
| RR Scheduler | 10 | 输出 `[Test RR Scheduler] PASS`：初始化、入队、时间片补满、出队、选择、`proc_tick` 置 `need_resched` |
| Stride Scheduler | 10 | 输出 `[Test Stride Scheduler] PASS`：按 stride 选择、选中后增加步长、空队列返回 NULL |
| check result | 30 | `priority` 的关键输出：fork 成功，5 个子进程设置优先级 5～1，所有用户进程退出，内存检查通过，没有 `user panic` |
| check output | 10 | 内存管理、页表、`kmalloc`、VMA/VMM 自检和时钟中断初始化的输出 |

## 2. 运行结果

**`make qemu`**（默认 Stride，运行默认用户程序 `exit`）：

<p align="center"><img src="../images/T7-make-qemu.png" width="75%"></p>
<p align="center">图 5-1　make qemu 的完整输出</p>

内核依次通过物理内存、页表、`kmalloc`、VMA/VMM 自检，打印 `sched class: stride_scheduler` 并开启时钟中断。用户程序 `exit` fork 子进程，等待其退出（`waitpid 3 ok.`、`exit pass.`），然后所有用户进程退出，内存检查通过。最后的 `initproc exit.` 是框架预期的 panic：`init_main` 返回后 `initproc` 不允许退出。

**`make grade`：**

<p align="center"><img src="../images/T7-make-grade.png" width="85%"></p>
<p align="center">图 5-2　make grade 结果：60/60</p>

RR 和 Stride 两个单元测例、`priority` 的输出检查和内核自检全部通过，总分 60/60，编译零警告。

各调度算法的运行截图和定量结果见功能模块二（RR）、功能模块三（Stride）、Challenge 1 和 Challenge 2。

---

## AI 协作开发的经验

**负责人：** 2413074-刘昀皓（nagilix）

### 1. 先让 AI 读懂“约定”，再让它写代码

调度类的 5 个接口本身很简单，真正容易出错的是框架与调度类之间没有写在接口里的约定：

- 正在运行的进程不在队列中；
- `pick_next` 只选不摘，`dequeue` 由 `schedule()` 随后调用；
- 斜堆的比较函数只认 `-1`；
- 评测会用一个清零的 `run_queue` 单独调用 `init`。

这些约定散落在 `sched.c`、`skew_heap.h` 和 `tools/test_lab6.c` 中，指导书没有说明。我们在生成代码之前先核对这些文件，把约定原样写进提示词的 [RELY]，生成的 RR 和 Stride 一次就通过了评测。

lab6 框架还删掉了 `schedule()`，只留下 lab4 的标记。如果直接让 AI “补回 lab4 的代码”，会得到一个与调度类无关的遍历版本，第二次唤醒进程时就会因为重复入队而 panic。所以先检查框架缺了什么，比直接生成更重要。

### 2. 用实验区分“实现错误”和“理论允许的误差”

Stride 下 `priority` 的结果是 `1 1 2 2 3`，看起来像 2:3:4:5:6，很容易被当成 bug 反复修改。我们没有直接改代码，而是把运行时间分别改成 10 秒、20 秒做实验，并对结果做线性拟合。结果说明偏差是一个与运行时间无关的常数，扣掉它后份额正好是 1:2:3:4:5。

这个结论又反过来写进了证明（绝对误差有界）和提示词的验收要求中。AI 能很快给出“看起来合理”的解释，但只有实验数据能判断这个解释对不对。

### 3. 测试要能暴露问题，而不只是证明“能跑”

Challenge 1 的第一版测试中，PRIO 的结果与 FIFO 完全相同，SJF 与 SRTF 也完全相同。这些并不是算法的 bug，而是测试负载没有设计好：

- 子进程在运行之后才设置优先级，调度器选择时大家的优先级都是 0；
- 所有作业同时到达时，SRTF 本来就和 SJF 一样。

我们为此在内核中增加了优先级继承和“延迟到达”机制，测试才真正区分出各算法。CFS 的“低权重作业几乎饿死”的问题，也是在 `schedbench` 的先后到达场景中才暴露的，`priority` 程序完全看不出来。

### 4. 让每个结论都有可复现的数据

报告中的每一组数据都来自真实运行，截图则用 `git archive` 导出的已提交代码重新生成，不使用工作区中未提交的修改：

- 各算法的平均指标；
- 时间片大小实验；
- Stride 与 CFS 的长时间实验。

需要临时修改参数的实验（例如改 `MAX_TIME_SLICE`、`MAX_TIME`）都在 WSL 中的副本里进行，不改动仓库代码。这样提交的代码始终能编译、`make grade` 始终是 60/60，报告中的数字也能由组员按同样的命令复现。
