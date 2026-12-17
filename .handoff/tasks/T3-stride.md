# T3 功能模块三：Stride Scheduling 调度算法
- 负责人：openfar    DDL：12-19    状态：完成    依赖：T0、T1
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
- （12-17，openfar 的 Claude 代做）代码、section、提示词均已完成。下一步：由 openfar 本人复核。

## 关键决策与结论
- `BIG_STRIDE = 0x7FFFFFFF`；比较用 `(int32_t)(a - b)`，严格返回 -1/0/1（斜堆只认 `comp == -1`）。
- 虚拟时间 `stride_pass`（最近一次选中时的最小 stride）：入队时把落后的 stride 抬上来，保证 stride 之差 ≤ BIG_STRIDE，新进程和久睡的进程不会独占 CPU。
- priority 为 0 时按 1 处理；`pick_next` 先改 stride 再由 `dequeue` 摘下是安全的（`skew_heap_remove` 靠 parent 指针）。
- 调度类切换：`sched.c` 中 `sched_class = &SCHED_CLASS`，Makefile `SCHED ?= stride`，`rr` → `default_sched_class`，其他 `xxx` → `xxx_sched_class`。切换前要 `make clean`。T5、T6 的新调度类都按这个约定命名。

## 验证结果
- `make` 零警告；`make grade` 60/60。
- 默认（Stride）运行 priority：acc 452000/728000/968000/1220000/1460000，`sched result: 1 2 2 3 3`（截图 `report/images/T3-stride-priority.png`）。
- 本地副本改 MAX_TIME：2 s / 10 s / 20 s 下线性拟合 acc = c + p·Δ，c 约 1～2 次选中、不随时间增长；扣除 c 后份额为 1:2:3:4:5；10 s、20 s 时 `sched result: 1 2 3 4 5`。
- section：`report/sections/T3-stride.md`（含正比证明）；提示词 `T3-stride.prompt.md`。

## 迭代素材
- 斜堆 `skew_heap_merge` 用 `comp(a, b) == -1` 判断堆序 → 比较函数直接返回差值时堆序失效 → 严格返回 -1/0/1。
- 新进程 stride 从 0 开始、久睡的进程停在过去，差值可能超过 2³¹，带符号比较也会出错 → 增加 `stride_pass`，入队时抬平。
- priority（2 秒）的 acc 之比约 1:1.5:2:2.5:3，看起来像 2:3:4:5:6 → 跑 10 s / 20 s 并拟合，偏差是与时间无关的常数（约 1～2 次选中）→ 实现正确，结论写进证明（绝对误差有界）。

## 留言
