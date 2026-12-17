# T4 功能模块一任务三：理解调度器框架
- 负责人：nagilix    DDL：12-19    状态：完成    依赖：T0（框架代码）；最终按 T1～T3 完成后的代码核实
- 主要文件：report/sections/T4-*, report/images/T4-*

## 要求
- 指导书「任务三：理解调度器框架的实现（理解题）」，在报告中分别完成：
  1. **调度类结构体分析**：解释 `struct sched_class` 中每个函数指针的作用和调用时机，分析为什么用函数指针组织调度接口，而不是直接实现固定的调度函数。
  2. **运行队列结构体分析**：比较 lab5 和 lab6 中 `struct run_queue` 的差异，说明为什么 lab6 的运行队列要同时支持链表和斜堆。
  3. **调度器框架函数分析**：分析 `sched_init()`、`wakeup_proc()`、`schedule()` 在 lab6 中的实现变化，说明它们如何与具体调度算法解耦。
  4. **调度类初始化流程**：描述从内核启动到调度器初始化完成的完整流程，分析 `default_sched_class` 如何与调度器框架建立关联。
  5. **进程调度流程**：绘制完整的进程调度流程图（时钟中断触发、`proc_tick` 被调用、`schedule()` 执行以及调度类各接口的调用顺序），解释 `need_resched` 标志的作用。
  6. **调度算法切换机制**：分析添加新的调度算法（如 Stride）时需要修改哪些代码，说明当前框架为什么便于切换调度算法。
- lab5 的框架代码可以用 `git show origin/lab5:code/kern/schedule/sched.c` 等取到，用于第 2、3 条的对比。
- 流程图画成图片（黑白、直角矩形，宋体 / Times New Roman），不要用代码块里的字符画。
- 交付：`report/sections/T4-sched-framework.md`（放在报告「功能模块一」之下，作为任务三），图放 `report/images/T4-*`。分析类任务，不需要提示词文件。

## 当前进度 / 下一步
- （12-17，openfar 的 Claude 以 nagilix 的身份代做，提交信息标注“（nagilix）”）section 与流程图已完成，已按 T1～T6 完成后的代码核实。下一步：由 nagilix 本人对照指导书和代码复核。

## 关键决策与结论
- lab5 没有 `struct run_queue`（sched.h 中只有两个声明），第 2 项按“lab5 用 proc_list 充当可运行集合”来对比。
- lab6 框架删去了 `schedule()`（只留 lab4 标记），第 3 项说明了 T0 按调度类改写的版本。
- `sched_init` 必须在 `proc_init` 之前：创建 initproc 时 `wakeup_proc` 会调用 `sched_class->enqueue`。

## 验证结果
- 流程图 `report/images/T4-sched-flow.png`（`.claude/tools/lab6-diagrams.py sched_flow` 生成）。
- section：`report/sections/T4-sched-framework.md`，6 项逐条回答；分析类任务，没有提示词文件。

## 迭代素材
- 无代码改动。

## 留言
