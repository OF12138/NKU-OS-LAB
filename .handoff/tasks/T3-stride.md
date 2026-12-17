# T3 功能模块三：Stride Scheduling 调度算法
- 负责人：openfar    DDL：12-19    状态：待开始    依赖：T0、T1
- 主要文件：code/kern/schedule/default_sched_stride.c, code/kern/schedule/sched.c, report/sections/T3-*

## 要求
- 在 `kern/schedule/default_sched_stride.c` 标有 `//lab6 function3 YOUR CODE` 处实现，并定义 `stride_sched_class`：
  ```c
  static int proc_stride_comp_f(void *a, void *b);
  static void stride_init(struct run_queue *rq);
  static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
  static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
  static struct proc_struct *stride_pick_next(struct run_queue *rq);
  static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
  ```
- 注意事项（指导书）：按优先级维护 stride 和步长；处理无符号整数溢出、优先级为零、空运行队列、时间片耗尽和运行队列状态同步；斜堆的 `lab6_run_pool`、`rq`、`proc_num` 保持一致；选出进程后按优先级更新其 stride。`stride_pick_next` 返回 stride 最小的进程，队列空时返回 `NULL`。
- 可用接口：`skew_heap_insert`、`skew_heap_remove`、`skew_heap_init`、`le2proc`、`assert`；`lab6_run_pool`、`lab6_stride`、`lab6_priority`、`time_slice`、`need_resched`、`BIG_STRIDE`。
- Tips（指导书）：完成后要在 `sched_init()` 中切换到 `stride_sched_class`；用 `priority.c` 观察各进程 CPU 时间是否大致符合优先级比例（指导书给出的参考输出为 `sched result: 1 1 2 2 3`，以实测为准）。
- 报告中必须完成（指导书原文逐条）：
  1. 提交本任务使用的完整 prompt。
  2. 说明提示词如何描述 Stride 调度规则、运行队列数据结构、stride 溢出处理和调度框架接口，并分析 AI 生成结果是否满足这些要求。
  3. 简要证明或说明：为什么经过足够多的时间片之后，每个进程分配到的时间片数目和优先级成正比。
- 交付：`report/sections/T3-stride.md`、`T3-stride.prompt.md`，截图放 `report/images/T3-*`。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
