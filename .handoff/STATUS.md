# Lab6 状态    截止：2026-12-20    集成负责人：openfar

## 目标
进程调度：填入 lab2～lab5 代码并完成 `alloc_proc`、`interrupt_handler` 的 Lab 6 更新；理解调度器框架（功能模块一任务三）；实现 Round Robin（功能模块二）与 Stride Scheduling（功能模块三），通过 `make grade`；完成 Challenge 1（其他基本调度算法与定量对比）和 Challenge 2（CFS）；交付 report.md 与 prompt.md。

## 任务看板
| ID | 任务 | 负责人 | DDL | 状态 | 主要文件 |
|----|------|--------|-----|------|----------|
| T0 | 环境与框架：导入 lab6 框架，填入 lab2～lab5 代码，Makefile 沿用 QEMU 4.1.1 | openfar | 12-17 | 完成 | code/kern/**, code/Makefile |
| T1 | 功能模块一任务一、二：更新 alloc_proc、interrupt_handler | openfar | 12-18 | 完成 | code/kern/process/proc.c, code/kern/trap/trap.c, report/sections/T1-* |
| T2 | 功能模块二：Round Robin 调度算法 | lyp | 12-19 | 完成 | code/kern/schedule/default_sched.c, report/sections/T2-* |
| T3 | 功能模块三：Stride Scheduling 调度算法 | openfar | 12-19 | 完成 | code/kern/schedule/default_sched_stride.c, code/kern/schedule/sched.c, report/sections/T3-* |
| T4 | 功能模块一任务三：理解调度器框架（含调度流程图） | nagilix | 12-19 | 完成 | report/sections/T4-*, report/images/T4-* |
| T5 | Challenge 1：其他基本调度算法（FIFO、SJF 等）与定量对比 | openfar | 12-20 | 完成 | code/kern/schedule/*, code/user/*, report/sections/T5-* |
| T6 | Challenge 2：Linux CFS 调度算法 | lyp | 12-20 | 完成 | code/kern/schedule/*, report/sections/T6-* |
| T7 | 整体逻辑分析；知识点与 OS 原理对应；公共章节 | nagilix | 12-20 | 完成 | report/sections/T7-* |
| T8 | 集成：report.md、prompt.md、最终 make grade | openfar | 12-20 | 待开始 | report/report.md, report/prompt.md |

## 集成状态
- make qemu ✅   make grade ✅（60/60，12-17）   report.md 已合并 ⬜   prompt.md 已合并 ⬜

## 全组须知
- 代码（12-17，T0）：lab2～lab5 代码与学习注释已填回（含 lab5 的 COW，默认开启）。lab6 框架删掉了 proc.c 里 lab4/lab5 的全部函数和调度类版本的 `schedule()`，T0 已补回并按调度框架改写 `schedule()`，细节见 T0「关键决策与结论」。`make grade` 共 60 分，会同时注入 RR 和 Stride 两个单元测例，要等 T2、T3 都提供调度类才能链接。
- 本 lab 没有分支任务。指导书要求的报告问题已逐条抄进各任务文件的「要求」，写 section 时按条回答。
- 依赖顺序：T0 → T1 → T2/T3/T5/T6（编码任务都要等 T0、T1 推送后再开始）；T4、T7 可以先读框架代码起草，最终按完成后的代码核实。
- 调度算法切换在 `sched_init()` 里完成（RR 为默认 `default_sched_class`）。T3、T5、T6 新增的调度类请用编译开关或宏选择，不要互相覆盖；最终提交时默认调度类与 `make grade` 的要求一致，具体以 T0 读出的评测脚本为准。
- 标记注释（`lab2`～`lab6`、`YOUR CODE`）保留，`YOUR CODE` 替换为实现者学号；不要改 `tools/` 下的评测文件。
- 代码（12-17，T5）：fork 时子进程继承父进程的 `lab6_priority` 和 `sched_burst`；新增系统调用 252～254（延迟到达、预计运行时间、调度统计）和 `WT_TIMER` 等待状态，见 T5「关键决策与结论」。新调度类一律命名为 `xxx_sched_class`，用 `make clean && make SCHED=xxx` 选择。
- 提示词：功能模块（T1、T2、T3）和 Challenge 的实现需要四段式提示词；分析类 section（T4、T7）不需要。
