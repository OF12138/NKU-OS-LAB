# T2 功能模块二：Round Robin 调度算法
- 负责人：lyp    DDL：12-19    状态：待开始    依赖：T0、T1
- 主要文件：code/kern/schedule/default_sched.c, report/sections/T2-*

## 要求
- 在 `kern/schedule/default_sched.c` 标有 `//lab6 function2 YOUR CODE` 处实现，并定义 `default_sched_class` 接入调度框架：
  ```c
  static void RR_init(struct run_queue *rq);
  static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
  static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
  static struct proc_struct *RR_pick_next(struct run_queue *rq);
  static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
  ```
- 注意事项（指导书）：正确维护运行队列、进程所属队列、进程数量和时间片；处理空队列、重复入队、时间片无效或耗尽、空闲进程等边界；修改队列时 `run_link`、`rq`、`proc_num` 保持一致；时间片耗尽时设置 `need_resched`。`RR_pick_next` 队列空时返回 `NULL`。最终通过编译和 `make grade`。
- 可用接口：`sched.h` 的 `struct sched_class`、`struct run_queue`，`proc.h` 的 `struct proc_struct`，`list_init`、`list_add_before`、`list_del_init`、`list_next`、`list_empty`、`le2proc`、`assert`。
- 报告中必须完成（指导书原文逐条）：
  1. 提交本任务使用的完整 prompt。
  2. 比较一个在 lab5 和 lab6 中均存在但实现不同的函数，说明为什么需要这一改动，以及不修改可能产生的问题（可参考 `kern/schedule/sched.c`）。
  3. 描述提示词让 AI 生成的 RR 调度模块如何实现各项调度接口，解释关键链表操作和边界情况的处理。
  4. 展示 `make grade` 的输出结果，并描述在 QEMU 中观察到的调度现象（截图）。
  5. 分析 RR 调度算法的优缺点，讨论时间片大小对系统性能的影响。
  6. 拓展思考：要让 AI 生成支持优先级的 RR 调度器，如何修改提示词？当前实现是否支持多核调度？如果不支持，提示词还要增加哪些要求？
- 交付：`report/sections/T2-rr.md`（按模板「功能模块」写，并回答上面 2～6）、`T2-rr.prompt.md`（实现 RR 的四段式提示词），截图放 `report/images/T2-*`。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
