# T6 Challenge 2：Linux 的 CFS 调度算法
- 负责人：lyp    DDL：12-20    状态：待开始    依赖：T0、T1；参考 T3（Stride 的斜堆用法）
- 主要文件：code/kern/schedule/*, report/sections/T6-*

## 要求
- 指导书原文：“在ucore的调度器框架下也可以实现Linux的CFS调度算法。可阅读相关Linux内核书籍或查询网上资料……然后大致实现在ucore中。”（指导书注明不计入成绩，但本组要求所有 Challenge 都高质量完成。）
- 指导书给的参考资料：Linux 内核文档「CFS 调度器」等。
- 实现要点建议：按 nice/权重累计 vruntime，选 vruntime 最小的进程（可复用斜堆），新进程和唤醒进程的 vruntime 初值要防止“饿死别人”或“被饿死”；在 ucore 中简化的地方要在报告里写明与 Linux 实现的差异。
- 用编译开关选择调度类（与 T5 的开关统一，例如 `make SCHED=cfs`），默认调度类不变，`make grade` 得分不能下降。
- 用 `priority.c` 或自写用户程序验证各进程获得的 CPU 时间与权重的关系。
- 交付：`report/sections/T6-cfs.md`、`T6-cfs.prompt.md`（实现的四段式提示词），截图放 `report/images/T6-*`。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
