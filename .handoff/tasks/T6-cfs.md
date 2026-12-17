# T6 Challenge 2：Linux 的 CFS 调度算法
- 负责人：lyp    DDL：12-20    状态：完成    依赖：T0、T1；参考 T3（Stride 的斜堆用法）
- 主要文件：code/kern/schedule/*, report/sections/T6-*

## 要求
- 指导书原文：“在ucore的调度器框架下也可以实现Linux的CFS调度算法。可阅读相关Linux内核书籍或查询网上资料……然后大致实现在ucore中。”（指导书注明不计入成绩，但本组要求所有 Challenge 都高质量完成。）
- 指导书给的参考资料：Linux 内核文档「CFS 调度器」等。
- 实现要点建议：按 nice/权重累计 vruntime，选 vruntime 最小的进程（可复用斜堆），新进程和唤醒进程的 vruntime 初值要防止“饿死别人”或“被饿死”；在 ucore 中简化的地方要在报告里写明与 Linux 实现的差异。
- 用编译开关选择调度类（与 T5 的开关统一，例如 `make SCHED=cfs`），默认调度类不变，`make grade` 得分不能下降。
- 用 `priority.c` 或自写用户程序验证各进程获得的 CPU 时间与权重的关系。
- 交付：`report/sections/T6-cfs.md`、`T6-cfs.prompt.md`（实现的四段式提示词），截图放 `report/images/T6-*`。

## 当前进度 / 下一步
- （12-17，openfar 的 Claude 以 lyp 的身份代做，提交信息标注“（lyp）”）代码、section、提示词均已完成。下一步：由 lyp 本人对照指导书和 Linux CFS 资料复核。

## 关键决策与结论
- `kern/schedule/sched_cfs.c` 中的 `cfs_sched_class`（`CFS_scheduler`），用 `make clean && make SCHED=cfs` 选择；`proc_struct` 末尾新增 `uint64_t cfs_vruntime`。
- 复用斜堆 `lab6_run_pool`，以 vruntime 为键。权重 `1024 × priority`（线性，与 Stride 的语义一致，不用 Linux 的 nice 表）。每节拍记 10 ms。latency 10 tick、min_gran 1 tick、唤醒粒度 1 tick。
- 放置：新进程 `min_vruntime + vslice`（START_DEBIT），睡醒的进程 `min_vruntime − latency/2`（GENTLE_FAIR_SLEEPERS），被抢占的保持不变；唤醒抢占和 check_preempt_tick 都实现了。
- 总权重要包含正在运行的 current（它不在堆中），见迭代素材。

## 验证结果
- 默认构建零警告，`make grade` 60/60。
- `make SCHED=cfs` 运行 priority（2 s）：acc 308000/648000/956000/1284000/1572000，`sched result: 1 2 3 4 5`（截图 `report/images/T6-cfs-priority.png`）。份额最大相对误差：2 s 时 3.2%、10 s 时 1.6%（Stride 分别为 52%、4.3%）。
- schedbench：场景 1 平均周转/等待/响应 66.2/47.8/4.6，调度 39 次；场景 2 为 68.6/50.2/5.8，调度 40 次。
- section：`report/sections/T6-cfs.md`；提示词 `T6-cfs.prompt.md`。

## 迭代素材
- schedbench 场景 2 中 B（权重 1024）+6 tick 到达后，直到其他作业全部结束才第一次运行（响应 78，平均响应 21.4）→ 新进程的 vslice 只用了队列中进程的权重，正在运行的 A 不在堆中没被计入，vslice = 整个周期 100 ms → 总权重加上 current（`cfs_total_load`）→ B 的响应降到 12，平均 5.8。

## 留言
