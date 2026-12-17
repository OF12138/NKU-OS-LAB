## Challenge 2：在 ucore 中实现 Linux 的 CFS 调度算法

**负责人：** 2414099-李云鹏（lyp）

### 1. CFS 的原理

CFS（Completely Fair Scheduler）从 Linux 2.6.23 起是普通进程的默认调度器，6.6 版起被 EEVDF 取代。它的出发点是“理想的多任务处理器”：n 个进程真正同时运行，权重为 wᵢ 的进程以 wᵢ / Σw 的速度前进。真实 CPU 一次只能运行一个进程，CFS 就尽量让每个进程实际得到的 CPU 时间接近这个理想值。

- **虚拟运行时间 vruntime。** 进程实际运行 Δt，vruntime 增加 Δt × NICE_0_LOAD / w，其中 NICE_0_LOAD = 1024 是 nice 值为 0 的进程的权重。权重越大，vruntime 涨得越慢。vruntime 可以理解成“按权重折算后已经用掉的 CPU 时间”。
- **选择规则。** 总是运行 vruntime 最小的进程，也就是相对于应得份额落后最多的那个。Linux 用红黑树按 vruntime 组织可运行进程，并缓存最左节点。
- **没有固定时间片。** 调度周期 `sched_period = max(sched_latency, nr_running × min_granularity)`：周期内每个进程至少运行一次，进程多时每人至少运行 `min_granularity`。进程在一个周期中的理想运行时间是 `period × w / Σw`。
- **min_vruntime。** 队列中最小 vruntime 的单调不减的近似，作为新进程和睡醒进程的放置基准。
- **放置规则。**
  - 新进程（`START_DEBIT`）放在 `min_vruntime + vslice` 之后，先让已有进程跑完这一轮，防止不断 fork 的进程挤占别人。
  - 睡醒的进程（`GENTLE_FAIR_SLEEPERS`）最多比 `min_vruntime` 少 `sched_latency / 2`。睡眠多的交互进程醒来后能较快运行，但不能凭着很久以前的小 vruntime 独占 CPU。
- **抢占。** 时钟节拍中，当前进程运行超过理想时间，或 vruntime 领先最左进程太多时被抢占（`check_preempt_tick`）。被唤醒的进程 vruntime 比当前进程小超过唤醒粒度时，也会抢占当前进程（`check_preempt_wakeup`）。

CFS 与 Stride 的思路一致：都维护一个“按权重折算的进度”，总选落后最多的进程。区别在于记账方式：

- Stride 每次选中固定加一个步长，不管实际运行了多久；
- CFS 按实际运行的时间记账，时间片也按权重分配。

### 2. 在 ucore 中的实现

新文件 `kern/schedule/sched_cfs.c` 实现 `cfs_sched_class`（名字 `CFS_scheduler`），用 `make clean && make SCHED=cfs` 选择。`struct proc_struct` 末尾增加 `uint64_t cfs_vruntime`，在 `alloc_proc` 中初始化为 0。运行队列复用框架的斜堆 `rq->lab6_run_pool`，以 vruntime 为键，堆顶就是 vruntime 最小的进程。

**参数：**

| 参数 | 取值 | 说明 |
|---|---|---|
| 权重 | `1024 × priority`（priority 为 0 时按 1） | ucore 中 priority 的语义是“份额与它成正比”（与 Stride 一致），所以权重取线性。如果照搬 Linux 的 nice 权重表（相邻 nice 约差 1.25 倍），priority 1～5 对应 5 个相邻 nice 值时，份额之比只有约 1 : 1.25 : 1.56 : 1.95 : 2.44，与 `priority.c` 的预期不符，也无法与 Stride 比较 |
| 记账粒度 | 每个节拍给当前进程加 `10 ms × 1024 / w` 纳秒 | ucore 只有 10 ms 的时钟节拍，无法像 Linux 那样按纳秒记录实际运行时间 |
| `sched_latency` | 10 个节拍（100 ms） | Linux 默认 6 ms（按 CPU 数放大）。ucore 的节拍是 10 ms，按比例放大，否则每个进程只能分到不足 1 个节拍 |
| `min_granularity` | 1 个节拍 | 一次至少运行 1 个节拍 |
| 唤醒粒度 | 1 个节拍（10 ms） | Linux 默认 1 ms |

**各接口：**

| 接口 | 实现 |
|---|---|
| `cfs_init` | 清空堆和链表，`proc_num = 0`，`min_vruntime = 0`，总权重 `cfs_load = 0` |
| `cfs_enqueue` | 按来源放置 vruntime（见下），然后插入斜堆，`proc_num++`，`cfs_load += w` |
| `cfs_dequeue` | 从斜堆摘下并清空节点，`proc_num--`，`cfs_load -= w` |
| `cfs_pick_next` | 空堆返回 NULL；否则更新 `min_vruntime`，返回堆顶，并设置它本轮的时间片 `period × w / Σw`（至少 1 个节拍） |
| `cfs_proc_tick` | vruntime 加上本节拍的折算时间，更新 `min_vruntime`，时间片减 1；时间片用完，或 vruntime 领先堆顶超过一个虚拟时间片时置 `need_resched` |

`cfs_enqueue` 按进程来源放置 vruntime，对应 Linux 的 `place_entity`。它只会把 vruntime 往前拉，不会往回退：

1. `proc == current`：被抢占或主动 yield 的进程，仍在竞争中，vruntime 不变。
2. `proc->runs == 0`：从未运行过的新进程。`vruntime = max(vruntime, min_vruntime + vslice)`，其中 `vslice = period × 1024 / (Σw + w)`。
3. 其他：睡醒的进程。`vruntime = max(vruntime, min_vruntime − latency / 2)`。如果它比当前进程落后超过唤醒粒度，给当前进程置 `need_resched`，实现唤醒抢占。

几个细节：

- **总权重要包含正在运行的进程。** ucore 中正在运行的进程不在队列里，`cfs_load` 只是队列中进程的权重之和。Linux 的 `cfs_rq->load` 包含正在运行的实体。所以新进程入队（由 `wakeup_proc` 调用）时，要把仍在运行的 `current` 的权重加回来，否则算出的虚拟时间片会偏大，见“实现迭代过程”。
- **溢出。** vruntime 是 64 位无符号数，比较时用 `(int64_t)(a − b)` 的符号，与 Stride 的做法相同。`min_vruntime − latency/2` 在开机初期可能“小于 0”，回绕成很大的无符号数，带符号比较仍然正确。
- **复用 `need_resched`。** 与其他调度类一样，`proc_tick` 和唤醒抢占都只置 `need_resched`，真正的切换在 `trap()` 返回前由 `schedule()` 完成。

**与 Linux CFS 的差异：**

| 方面 | Linux CFS | 本实现 |
|---|---|---|
| 运行队列 | 红黑树，缓存最左节点 | 斜堆（框架已有），取最小 O(1)，插入、删除均摊 O(log n) |
| 权重 | nice −20～19 查表 `sched_prio_to_weight`，相邻 nice 约差 1.25 倍 | `1024 × priority`，线性 |
| 记账 | `update_curr` 按纳秒记录实际运行时间，在每个调度点都更新 | 每个时钟节拍记 10 ms |
| 时间参数 | latency 6 ms、min_granularity 0.75 ms、唤醒粒度 1 ms，并按 CPU 数放大 | 10、1、1 个节拍 |
| 正在运行的进程 | 仍在 `cfs_rq` 中计入负载，`curr` 单独记录 | 不在堆中，计算负载时手动加上 |
| 未实现 | — | 组调度（cgroup）、多核负载均衡、CPU 带宽控制、`yield_to`、NUMA，以及 6.6 之后的 EEVDF |

### 3. 验证

默认构建（Stride）零警告，`make grade` 仍为 60/60。

**CPU 时间与权重成正比。** `make SCHED=cfs` 后运行 `priority`：

<p align="center"><img src="../images/T6-cfs-priority.png" width="60%"></p>
<p align="center">图 6-1　CFS 调度下运行 priority：五个子进程的 acc 之比接近 1:2:3:4:5</p>

5 个子进程的 acc 为 308 000、648 000、956 000、1 284 000、1 572 000，只运行 2 秒就得到 `sched result: 1 2 3 4 5`。在本地副本中把运行时间改成 10 秒，与 Stride 对照。“份额”是各进程 acc 占总和的比例 × 15，理想值为 1、2、3、4、5：

| 调度器 | 运行时间 | acc 之比 | 份额 | 最大相对误差 |
|---|---:|---|---|---:|
| CFS | 2 s | 1 : 2.08 : 3.08 : 4.19 : 5.14 | 0.97, 2.01, 2.98, 4.06, 4.98 | 3.2% |
| CFS | 10 s | 1 : 1.94 : 2.95 : 3.95 : 4.91 | 1.02, 1.98, 3.00, 4.02, 4.99 | 1.6% |
| Stride | 2 s | 1 : 1.49 : 1.95 : 2.48 : 2.94 | 1.52, 2.27, 2.97, 3.77, 4.47 | 52% |
| Stride | 10 s | 1 : 1.94 : 2.88 : 3.82 : 4.73 | 1.04, 2.02, 3.01, 3.99, 4.93 | 4.3% |

（表中 CFS 2 s 一行取自另一次运行，与图 6-1 的数值相差不到 1%。）

CFS 在 2 秒时就很准确，Stride 要 10 秒左右才接近。原因有两个：

- Stride 每次选中收一个固定步长，而一次选中会运行一整个 5 tick 的时间片，记账粒度是 5 个节拍；CFS 按实际运行的节拍记账，粒度是 1 个节拍。
- CFS 的时间片本身按权重分配（周期 10 个节拍，权重 1～5 的进程每轮分到约 1～3 个节拍），每一轮内的份额就接近比例。

所以 CFS 的绝对误差比 Stride 小得多（功能模块三证明了 Stride 的误差有界，但上界与时间片长度成正比）。

**schedbench 指标。** 用 Challenge 1 的 `schedbench` 测量，并与几种分时算法对比（单位 tick）：

| 算法 | 场景 1 平均周转 | 平均等待 | 平均响应 | 调度次数 | 场景 2 平均周转 | 平均等待 | 平均响应 | 调度次数 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| RR | 57.6 | 39.2 | 9.8 | 21 | 52.6 | 34.2 | 6.4 | 21 |
| Stride | 59.4 | 41.0 | 9.4 | 21 | 54.4 | 36.0 | 3.6 | 21 |
| MLFQ | 61.6 | 43.2 | 4.0 | 21 | 58.0 | 39.6 | 0.0 | 23 |
| CFS | 66.2 | 47.8 | 4.6 | 39 | 68.6 | 50.2 | 5.8 | 40 |

- **响应时间。** CFS 的平均响应时间只有 4.6、5.8 tick，与 MLFQ 接近，明显好于 RR 和 Stride。时间片按权重切得细（多数为 1～3 个节拍），新进程最多等一个调度周期。
- **周转时间。** CFS 的平均周转时间最长。它追求的是“每一时刻都按权重分配”，所有作业交织运行，短作业不会被优先做完。此外权重与作业长度无关，例如最短的 D 优先级只有 2。
- **调度次数。** 时间片短，切换次数约为 RR 的两倍。在真实系统中，这是 CFS 用 `min_granularity` 限制最小时间片的原因。

总的来说，CFS 适合通用的分时系统：不需要预知作业长度，按权重精确分配 CPU，响应时间短，没有饥饿。代价是更多的上下文切换，平均周转时间也不如 SJF 类算法。

### 4. 最终提示词

<!-- include:T6-cfs.prompt.md -->

### 5. 实现迭代过程

#### 第一次迭代：后到达的低权重作业几乎饿死

**遇到的问题：**

- 问题：第一版 `cfs_enqueue` 给新进程计算虚拟时间片时，只用了队列中进程的权重之和 `cfs_load`。`priority` 的结果正常（`sched result: 1 2 3 4 5`），但在 `schedbench` 场景 2 中，优先级最低的 B（权重 1024）在 +6 tick 到达后，直到其他作业全部结束才第一次运行：响应时间 78 tick，平均响应 21.4。
- 原因：B 到达时，只有 A 在运行，A 不在队列中，`cfs_load = 0`。算出的 vslice = 100 ms × 1024 / 1024 = 100 ms，B 被放在 `min_vruntime + 100 ms` 处。A 的权重为 3072，每个节拍 vruntime 只涨 3.3 ms，要 30 个节拍才能追上 B。之后到达的 C、E 权重更大，vslice 更小，被放在 B 的前面，涨得也更慢。B 就一直排在后面。

**问题解决策略：**

- 对照 Linux 的实现：`cfs_rq->load` 包含正在运行的实体，`sched_vslice` 是用包括新进程在内的总权重计算的。
- 新增 `cfs_total_load()`：仍在运行的 `current`（非 idle、状态为 RUNNABLE）的权重也计入总权重。`wakeup_proc` 入队时 `current` 一定不在队列中（`schedule()` 关中断执行，它的入队与出队之间不会发生唤醒），所以不会重复计算。
- 在提示词的 [SPECIFICATION] 第 1 条中写明“总权重必须包含正在运行的进程”。
- 修改后，场景 2 中 B 的响应时间降到 12 tick，平均响应时间从 21.4 降到 5.8，`priority` 的结果不变。

**最终结果：**

- ✅ 编译通过（零警告），默认 Stride 下 `make grade` 60/60
- ✅ `make SCHED=cfs` 下 `priority` 运行 2 秒即为 `sched result: 1 2 3 4 5`，份额的最大相对误差 3.2%
- ✅ `schedbench` 两个场景都能完整运行，平均响应时间 4.6、5.8 tick，没有作业被饿死
