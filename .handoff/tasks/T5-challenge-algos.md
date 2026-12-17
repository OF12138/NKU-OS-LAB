# T5 Challenge 1：实现其他基本调度算法
- 负责人：openfar    DDL：12-20    状态：完成    依赖：T0、T1；T2（RR 作为对照）、T3（Stride 作为对照）
- 主要文件：code/kern/schedule/*, code/user/*, report/sections/T5-*

## 要求
- 指导书原文：“在 ucore 上实现尽可能多的各种基本调度算法（FIFO、SJF 等），并设计各种测试用例，能够定量分析各种调度算法在不同指标上的差异，说明各调度算法的适用范围。”
- 新调度类用编译开关选择（例如 `make SCHED=fifo`），默认调度类保持 `make grade` 要求的那个，`make grade` 得分不能下降。
- 测试用例要能输出可比较的指标（如周转时间、等待时间、响应时间、吞吐量），各算法在同一组负载下对比，写进报告并说明适用范围。
- 交付：`report/sections/T5-challenge-algos.md`、`T5-challenge-algos.prompt.md`（实现的四段式提示词），图表放 `report/images/T5-*`。

## 当前进度 / 下一步
- （12-17，openfar 的 Claude 代做）代码、section、两段提示词均已完成。下一步：由 openfar 本人复核；T6（CFS）用同一个 schedbench 做对比。

## 关键决策与结论
- 新调度类在 `kern/schedule/sched_basic.c`：`fifo/sjf/srtf/prio/mlfq_sched_class`，`make clean && make SCHED=<名字>` 选择，默认仍是 Stride。
- 新增接口（T6 等可以复用）：
  - `libs/schedstat.h` 中的 `struct sched_stat`；
  - 系统调用 `SYS_lab6_set_delay 252`、`SYS_lab6_set_burst 253`、`SYS_lab6_sched_stat 254`，用户库 `lab6_set_delay/lab6_set_burst/lab6_sched_stat`；
  - proc 新字段 `sched_burst/sched_cpu/sched_arrive/sched_first/sched_level/sched_delay/sched_wake`；
  - `WT_TIMER` 等待状态，时钟中断中由 `sched_timer_wakeup` 唤醒。
- fork 时子进程继承父进程的 `lab6_priority` 和 `sched_burst`。这对 `priority` 程序也有影响：子进程先以父进程的优先级 6 运行，再改成自己的优先级。grade 不受影响。
- 测试程序 `user/schedbench.c`：5 个作业（40/8/24/4/16 tick，优先级 3/1/5/2/4），场景 1 同时到达，场景 2 延迟 0/6/10/14/20。

## 验证结果
- `make` 零警告；默认 `make grade` 60/60。
- schedbench 场景 1 / 场景 2 的平均周转（tick）：FIFO 65.6/55.6，SJF 37.6/49.2，SRTF 37.6/33.6，RR 57.6/52.6，PRIO 64.2/58.0，MLFQ 61.6/58.0，Stride 59.4/54.4；完整数据见 section。
- FIFO、SJF 场景 1 的实测值与手算的理论值一致。
- 图：`report/images/T5-sched-compare.png`（由 `.claude/tools/lab6-diagrams.py sched_compare` 生成）、`T5-schedbench-srtf.png`（终端截图）。

## 迭代素材
- PRIO 结果与 FIFO 完全相同（平均周转 65.6）→ 子进程运行后才设置优先级，被选中时大家都是 0 → fork 继承优先级，父进程在 fork 前设置。
- 只有同时到达场景时 SJF 与 SRTF 结果完全相同；子进程自己睡眠来“晚到”不可行（没有 sleep 系统调用，非抢占算法下也轮不到它）→ 内核实现延迟到达（`lab6_set_delay` + `WT_TIMER`），增加场景 2。
- 子进程被 waitpid 回收后 PCB 释放，统计查不到 → do_exit 时存进 32 项环形表。

## 留言
