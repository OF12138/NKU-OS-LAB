# T1 功能模块一任务一、二：更新 alloc_proc 与 interrupt_handler
- 负责人：openfar    DDL：12-18    状态：待开始    依赖：T0
- 主要文件：code/kern/process/proc.c, code/kern/trap/trap.c, report/sections/T1-*

## 要求
- 任务一 `static struct proc_struct *alloc_proc(void);`（`kern/process/proc.c`，标记 `//lab6 function1-1 YOUR CODE update alloc_proc`）：初始化 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`。
  - 注意事项（指导书）：不能删除或改写前序实验对其他字段的初始化；字段与 `struct proc_struct` 的实际定义一致，链表和斜堆节点不能留未定义内容；不能提前把进程加入运行队列。
- 任务二 `void interrupt_handler(struct trapframe *tf);`（`kern/trap/trap.c`，标记 `//lab6 function1-2 YOUR CODE update interrupt_handler`）：`IRQ_S_TIMER` 分支重新设置下一次时钟事件、更新时钟计数，在 `current` 有效时调用 `sched_class_proc_tick(current)`。
  - 注意事项（指导书）：不能删除其他中断原因的处理；不能在中断处理函数里写死某一种调度算法；时钟事件要能持续触发。
- 交付：`report/sections/T1-proc-trap-update.md`（按模板「功能模块」写：函数签名、功能说明、最终提示词、实现迭代过程）与 `T1-proc-trap-update.prompt.md`（两段四段式提示词，任务一、任务二各一段）。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
