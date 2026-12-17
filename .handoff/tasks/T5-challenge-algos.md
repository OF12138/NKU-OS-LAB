# T5 Challenge 1：实现其他基本调度算法
- 负责人：openfar    DDL：12-20    状态：待开始    依赖：T0、T1；T2（RR 作为对照）、T3（Stride 作为对照）
- 主要文件：code/kern/schedule/*, code/user/*, report/sections/T5-*

## 要求
- 指导书原文：“在 ucore 上实现尽可能多的各种基本调度算法（FIFO、SJF 等），并设计各种测试用例，能够定量分析各种调度算法在不同指标上的差异，说明各调度算法的适用范围。”
- 新调度类用编译开关选择（例如 `make SCHED=fifo`），默认调度类保持 `make grade` 要求的那个，`make grade` 得分不能下降。
- 测试用例要能输出可比较的指标（如周转时间、等待时间、响应时间、吞吐量），各算法在同一组负载下对比，写进报告并说明适用范围。
- 交付：`report/sections/T5-challenge-algos.md`、`T5-challenge-algos.prompt.md`（实现的四段式提示词），图表放 `report/images/T5-*`。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
