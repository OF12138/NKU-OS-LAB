# T1 功能模块一任务一、二：更新 alloc_proc 与 interrupt_handler
- 负责人：openfar    DDL：12-18    状态：完成    依赖：T0
- 主要文件：code/kern/process/proc.c, code/kern/trap/trap.c, report/sections/T1-*

## 要求
- 任务一 `static struct proc_struct *alloc_proc(void);`（`kern/process/proc.c`，标记 `//lab6 function1-1 YOUR CODE update alloc_proc`）：初始化 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`。
  - 注意事项（指导书）：不能删除或改写前序实验对其他字段的初始化；字段与 `struct proc_struct` 的实际定义一致，链表和斜堆节点不能留未定义内容；不能提前把进程加入运行队列。
- 任务二 `void interrupt_handler(struct trapframe *tf);`（`kern/trap/trap.c`，标记 `//lab6 function1-2 YOUR CODE update interrupt_handler`）：`IRQ_S_TIMER` 分支重新设置下一次时钟事件、更新时钟计数，在 `current` 有效时调用 `sched_class_proc_tick(current)`。
  - 注意事项（指导书）：不能删除其他中断原因的处理；不能在中断处理函数里写死某一种调度算法；时钟事件要能持续触发。
- 交付：`report/sections/T1-proc-trap-update.md`（按模板「功能模块」写：函数签名、功能说明、最终提示词、实现迭代过程）与 `T1-proc-trap-update.prompt.md`（两段四段式提示词，任务一、任务二各一段）。

## 当前进度 / 下一步
- （12-17，openfar 的 Claude 代做）代码、section、提示词均已完成。下一步：由 openfar 本人对照指导书复核。

## 关键决策与结论
- `alloc_proc`（`//lab6 function1-1 2411264`）：`rq=NULL`、`list_init(run_link)`、`time_slice=0`、`skew_heap_init(lab6_run_pool)`、`lab6_stride=0`、`lab6_priority=0`（0 表示未设置，调度类按 1 处理）。不在这里入队，入队统一由 `do_fork` 末尾的 `wakeup_proc` 完成。
- `interrupt_handler` 的 `IRQ_S_TIMER`（`//lab6 function1-2 2411264`）：`clock_set_next_event(); ticks++; if (current) sched_class_proc_tick(current);`。删除了 lab5 的“每 TICK_NUM 次置 need_resched”，时间片只在调度类中定义。

## 验证结果
- `make` 零警告；与 T2、T3 一起 `make grade` 60/60。
- `make SCHED=rr` 运行 priority：acc 980000/968000/976000/964000/984000，`sched result: 1 1 1 1 1`。
- section：`report/sections/T1-proc-trap-update.md`；提示词：`T1-proc-trap-update.prompt.md`（两段）。

## 迭代素材
- 只补回 lab5 的时钟中断时，用临时 FIFO 类跑 priority → `sched result: 1 1 0 0 0`，前两个子进程 acc 约 2384000，后三个只有 4000～28000 → lab5 每 100 tick 才让出一次，2 秒内只切换两次，调度类的 `proc_tick` 根本没被调用 → 改为每个 tick 调用 `sched_class_proc_tick`。
- `lab6_priority` 初值取 0 还是 1 → 取 0 表示未设置，除零防护放在 Stride 的 `pick_next`（priority 0 按 1 处理）。

## 留言
