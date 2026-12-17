# T2 功能模块二：Round Robin 调度算法
- 负责人：lyp    DDL：12-19    状态：完成    依赖：T0、T1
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
- （12-17，openfar 的 Claude 以 lyp 的身份代做，提交信息标注“（lyp）”）代码、section、提示词均已完成。下一步：由 lyp 本人对照指导书复核自己负责的代码和 section，有问题直接改。

## 关键决策与结论
- `default_sched.c`（`//lab6 function2 2414099`）：`RR_init` 自己设置 `max_time_slice`（评测会用清零的 rq 单独调用 `init`）；`RR_enqueue` 插到队尾，`time_slice <= 0` 或超过上限时补满，在合法范围内时保留剩余部分；`RR_dequeue` 用 `list_del_init`，配合 `enqueue` 中的 `assert(list_empty)` 防止重复入队；`RR_pick_next` 只返回不摘下。
- 最终默认调度类是 Stride（用户决定），RR 用 `make clean && make SCHED=rr` 选择。

## 验证结果
- `make` 零警告；`make grade` 60/60（截图 `report/images/T2-make-grade.png`）。
- `make SCHED=rr` 运行 priority：acc 976000/984000/980000/980000/980000，`sched result: 1 1 1 1 1`（截图 `T2-rr-priority.png`）。
- 时间片实验（本地副本改 `MAX_TIME_SLICE`，schedbench 场景 1）：时间片 1/2/5/10/20/40 时平均响应 2.2/4.2/10.2/17.8/29.8/47.6 tick，调度次数 97/51/21/12/8/6；时间片 40 时退化为 FIFO。
- section：`report/sections/T2-rr.md`（含图 2-1 `T2-rr-queue.png`，由 `.claude/tools/lab6-diagrams.py` 生成）；提示词 `T2-rr.prompt.md`。

## 迭代素材
- 评测 `tools/test_lab6.c` 用 memset 清零的 rq 调 `init` 后断言 `max_time_slice == MAX_TIME_SLICE` → 框架 `sched_init` 是在调用 `init` 之前设置的 → `RR_init` 自己设置。
- 框架 sched.c 没有调度类版本的 `schedule()`（T0 补上）→ 生成 RR 前先在提示词里写明调用顺序：enqueue(current) → pick_next → dequeue。
- 每次入队都重置时间片会让睡眠/yield 回来的进程多拿 CPU → 拆成三种情况：补满、截断、保留。

## 留言
