## 功能模块三：Stride Scheduling 调度算法

**负责人：** 2411264-张远（openfar）

### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/schedule/default_sched_stride.c
#define BIG_STRIDE 0x7FFFFFFF
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class stride_sched_class;    // name = "stride_scheduler"
// kern/schedule/sched.c、Makefile
void sched_init(void);                    // 按 SCHED 开关选择调度类，默认 stride
```

**功能说明：**

RR 让每个进程轮流运行，不区分优先级。Stride Scheduling 要做到按比例分配：优先级为 p 的进程得到的 CPU 时间与 p 成正比。做法如下：

- 每个进程有一个“行程”值 stride。每次被选中运行，stride 就增加一个“步长” `pass = BIG_STRIDE / priority`。
- 调度器总是选择 stride 最小的进程。
- 优先级越高，步长越小，stride 增长得越慢，被选中得就越频繁。

可以把 stride 理解成“按优先级折算后的已用 CPU 时间”。调度器总是让折算后用得最少的进程运行。

#### 1. 实现要点

**数据结构：斜堆。** 每次都要取 stride 最小的进程，所以可运行进程放在 `rq->lab6_run_pool` 指向的斜堆（skew heap）中，以 stride 为键组成小根堆：

- 取最小值：O(1)，即堆顶。
- 插入、删除：均摊 O(log n)。

每个进程通过自己的 `proc->lab6_run_pool` 节点挂在堆里。`rq->lab6_run_pool` 是堆顶指针，NULL 表示空堆。`skew_heap_insert/remove` 返回新的堆顶，调用后必须写回 `rq->lab6_run_pool`。本调度类不使用 `run_list` 链表，但 `init` 中仍然初始化它，保持运行队列的结构完整。

| 接口 | 实现 |
|---|---|
| `proc_stride_comp_f` | `c = (int32_t)(p->lab6_stride - q->lab6_stride)`，c < 0 返回 -1，c == 0 返回 0，c > 0 返回 1 |
| `stride_init` | `run_list` 初始化，`lab6_run_pool = NULL`，`proc_num = 0`，`max_time_slice = MAX_TIME_SLICE`，虚拟时间 `stride_pass = 0` |
| `stride_enqueue` | stride 落后于 `stride_pass` 时，先抬到 `stride_pass`。然后 `skew_heap_insert` 插入并写回堆顶；时间片 ≤ 0 或超过上限时补满；设置 `proc->rq`，`proc_num++` |
| `stride_dequeue` | 断言 `proc->rq == rq && proc_num > 0`。`skew_heap_remove` 摘下并写回堆顶，`skew_heap_init` 清空节点，`proc_num--` |
| `stride_pick_next` | 空堆返回 NULL。否则取堆顶进程 p，priority 为 0 时按 1 处理；记 `stride_pass = p->lab6_stride`，然后 `p->lab6_stride += BIG_STRIDE / priority`，返回 p |
| `stride_proc_tick` | 与 RR 相同：时间片减 1，减到 0 置 `need_resched` |

几处细节：

- **比较函数必须严格返回 -1/0/1。** 框架的 `skew_heap_merge` 用 `comp(a, b) == -1` 判断堆序。如果直接返回差值（例如 -5），条件永远不成立，斜堆就退化成按插入顺序排列。
- **先改 stride、再摘下是安全的。** `pick_next` 返回时进程还在堆中，`schedule()` 随后才调用 `dequeue`。`skew_heap_remove` 靠节点自己的 `parent` 指针找到位置，再把它的左右子树合并，过程中不比较这个节点自己的键。所以它的 stride 先被改大，不影响摘除，也不破坏其余部分的堆序。
- **优先级为 0。** `alloc_proc` 把 `lab6_priority` 初始化为 0，表示“未设置”。`pick_next` 中按 1 处理：既不会除零，也让它得到最大的步长，即最低的优先级。这与框架 `lab6_set_priority` 把 0 改成 1 的语义一致。
- **相同 stride 的次序。** 斜堆插入时，键相等的新节点会成为新的根（`comp == -1` 不成立时取第二个参数）。所以 stride 相同时，后插入的先运行。图 3-1 中 5 个子进程按 pid 7、6、5、4、3 的顺序打印 `set priority`，就是这个原因：它们创建时继承父进程的优先级，入队时 stride 都被抬到同一个 `stride_pass`。

**切换调度类。** 指导书要求完成 Stride 后在 `sched_init()` 中改用 `stride_sched_class`。为了同时保留 RR 和 Challenge 中的其他算法，没有直接改写那一行，而是在编译时选择：

- `sched.c` 中写 `sched_class = &SCHED_CLASS;`，宏 `SCHED_CLASS` 未定义时取 `default_sched_class`。
- Makefile 增加开关 `SCHED ?= stride`：`make SCHED=rr` 传入 `-DSCHED_CLASS=default_sched_class`，其他名字 `xxx` 传入 `-DSCHED_CLASS=xxx_sched_class`。
- 切换算法前要先 `make clean`。

#### 2. 溢出处理：为什么 BIG_STRIDE = 0x7FFFFFFF

`lab6_stride` 是 32 位无符号数，只增不减，运行足够久一定会回绕。回绕之后，直接比较 `a < b` 会出错：刚回绕的进程 stride 很小，会被误认为落后最多，连续霸占 CPU。

解决办法是比较差值的符号：`(int32_t)(a - b) < 0` 就认为 a 在 b 之前。无符号减法在模 2³² 下进行，只要两个值的“真实差”的绝对值小于 2³¹，差值解释成 `int32_t` 后的符号就是正确的，回绕与否都不影响。

所以要保证任意两个可运行进程的 stride 之差始终小于 2³¹。下一小节的不变式证明：stride 之差不超过最大步长。最大步长是优先级为 1 时的 `BIG_STRIDE / 1`，取 `BIG_STRIDE = 2³¹ − 1 = 0x7FFFFFFF` 正好满足要求。

上面的不变式只对一直在竞争的进程成立。两类进程会破坏它：

- 新创建的进程（stride 为 0）；
- 睡眠很久的进程（stride 停在过去）。

系统运行久了，它们的 stride 与其他进程的差可能超过 2³¹，比较就会出错。即使没有超过，它们也会凭着很小的 stride 连续运行很长时间，直到“追上”其他进程。

为此记录一个“虚拟时间” `stride_pass`：最近一次被选中的进程在加步长之前的 stride，也就是当时全体可运行进程中的最小值。入队时，如果进程的 stride 落后于它（同样用带符号差值判断），就把它抬到 `stride_pass`，从“现在”开始和其他进程竞争。这与 Waldspurger 论文中新客户以 `global_pass` 加入的做法相同。

#### 3. 证明：时间片数与优先级成正比

设有 n 个一直可运行的 CPU 密集型进程，优先级为 p₁, …, pₙ，步长 sᵢ = B / pᵢ（B = BIG_STRIDE），最大步长 s_max = B / p_min ≤ B。
B 取 2³¹ − 1，整数除法的舍入误差相对于 sᵢ 小于 10⁻⁸，忽略不计。

**不变式：任意时刻，max Sᵢ − min Sⱼ ≤ s_max。**

对调度次数归纳：

- 开始时各进程的 stride 都相同（新进程入队时都被抬到同一个 `stride_pass`），差为 0，成立。
- 设某次调度前成立，调度器选中当前最小者 m，并令 S_m ← S_m + s_m。
- 新的 S_m ≤ 旧的 min + s_max；其余进程的 stride 不变。
- 所以新的最大值 ≤ max(旧 max, 旧 min + s_max) ≤ 旧 min + s_max。
- 而新的最小值 ≥ 旧 min，所以新的 max − min ≤ s_max，仍然成立。
- 新进程或睡醒的进程入队时被抬到 `stride_pass`，即上一次选择时的最小值。上一次选择后，所有 stride 都不超过 `stride_pass + s_max`，所以加入后不变式依然成立。

**推论：被选中的次数与优先级成正比。**

设进程 i 已被选中 kᵢ 次，则 Sᵢ = Sᵢ(0) + kᵢ·sᵢ。由不变式，对任意 i、j：

$$\left| k_i\frac{B}{p_i} - k_j\frac{B}{p_j} \right| \le s_{\max}
\quad\Longrightarrow\quad
\left| \frac{k_i}{p_i} - \frac{k_j}{p_j} \right| \le \frac{1}{p_{\min}}$$

右边是与运行时间无关的常数。总选择次数 K = Σkᵢ → ∞ 时，kᵢ/pᵢ 和 kⱼ/pⱼ 都趋于无穷，而它们的差有界。因此：

$$\frac{k_i}{k_j} \to \frac{p_i}{p_j}$$

CPU 密集型进程每次被选中都会用满一个时间片（`max_time_slice` 个 tick），所以它分到的时间片数就是 kᵢ，与优先级成正比。

证明同时说明了一点：**绝对误差有上界，相对误差随时间趋于 0。** 每个进程最多比“理想份额”多或少常数个时间片。运行时间短时，这个常数占的比例大，比例看起来就不准。

#### 4. 运行结果与验证

`make grade` 为 60/60，其中 Stride Scheduler 单元测例通过（截图见功能模块二）。默认编译（Stride）后运行 `priority`：

<p align="center"><img src="../images/T3-stride-priority.png" width="60%"></p>
<p align="center">图 3-1　Stride 调度下运行 priority：CPU 时间随优先级 1～5 递增</p>

5 个子进程的优先级为 1～5，acc 分别为 452 000、728 000、968 000、1 220 000、1 460 000，单调递增，`sched result: 1 2 2 3 3`。这一行是各进程 acc 与第一个进程之比四舍五入的结果，指导书的参考输出是 `1 1 2 2 3`，以实测为准。比值约为 1 : 1.6 : 2.1 : 2.7 : 3.2，还没有达到 1:2:3:4:5。

按照上一小节的结论，偏差应来自一个与运行时间无关的常数。为了验证这一点，在本地副本中把 `priority.c` 的 `MAX_TIME` 从 2 秒改成 10 秒、20 秒，各跑一次。然后对 acc 做线性拟合 accᵢ = c + pᵢ·Δ：

| 运行时间 | acc（优先级 1～5，单位千） | acc 之比 | 拟合 Δ（千） | 常数 c（千） | c 相当于几次选中 | (acc − c) / Δ |
|---:|---|---|---:|---:|---:|---|
| 2 s | 488、728、952、1212、1436 | 1 : 1.49 : 1.95 : 2.48 : 2.94 | 238 | 249 | 2.1 | 1.00 : 2.01 : 2.95 : 4.05 : 4.99 |
| 10 s | 1668、3236、4808、6380、7888 | 1 : 1.94 : 2.88 : 3.82 : 4.73 | 1558 | 121 | 1.0 | 0.99 : 2.00 : 3.01 : 4.02 : 4.98 |
| 20 s | 3376、6496、9632、12720、15872 | 1 : 1.92 : 2.85 : 3.77 : 4.70 | 3122 | 254 | 2.1 | 1.00 : 2.00 : 3.00 : 3.99 : 5.00 |

“相当于几次选中”的算法：用总 acc 除以总选择次数（运行时间 × 100 tick/s ÷ 5 tick），得到一次选中对应的 acc。

- 2 秒时 Δ ≈ c，所以第一个进程的 acc ≈ 2Δ，比值看起来像 2:3:4:5:6。指导书参考输出 `1 1 2 2 3` 也是这个原因。
- 运行时间增加到 10 倍，Δ 随之增加到约 13 倍，c 却始终在 1～2 次选中之间。扣掉 c 之后，五个进程的份额在三种运行时间下都严格是 1:2:3:4:5。sched result 在 10 秒、20 秒时都是 `1 2 3 4 5`。
- c 的来源：开始时 5 个子进程的 stride 相同、优先级都继承自父进程，各自先运行一次；此外还有每次选中的整数取整。这正是证明中的“有界绝对误差”。

### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

<!-- include:T3-stride.prompt.md -->

**提示词如何描述关键要求，以及生成结果是否满足：**

| 要求 | 提示词中的描述 | 生成结果 |
|---|---|---|
| 调度规则 | [PROMPT] 中写明“每次被选中时 stride 增加 `BIG_STRIDE / priority`，总选 stride 最小的进程”；[SPECIFICATION] 第 5 条规定在 `pick_next` 中更新 stride，以及只返回不摘下 | 满足。stride 在 `pick_next` 中更新，`dequeue` 由 `schedule()` 调用 |
| 运行队列数据结构 | [RELY] 给出斜堆的结构体、三个接口的原型，以及 `comp(a, b) == -1` 的判断方式；[SPECIFICATION] 要求写回新的堆顶，并保持 `rq`、`proc_num` 与堆一致 | 满足。比较函数严格返回 -1/0/1，`enqueue`/`dequeue` 都写回堆顶，摘下后清空节点 |
| stride 溢出 | [SPECIFICATION] 第 1 条要求用 `(int32_t)(a - b)` 比较，并说明 `BIG_STRIDE` 的取值理由；第 3 条要求把落后的 stride 抬到虚拟时间 | 满足。`BIG_STRIDE = 0x7FFFFFFF`，比较和“落后”判断都用带符号差值 |
| 调度框架接口 | [RELY] 给出 `struct sched_class`、`run_queue`、`sched_init` 的原文和 `schedule()` 的调用顺序；[GUARANTEE] 列出全部接口，包括 `sched_init` 的切换要求 | 满足。`make grade` 两项测例通过，`make SCHED=rr` 可以切回 RR |
| 优先级为 0、空队列、时间片 | [SPECIFICATION] 中分别写成 Case 和 Post-Condition | 满足。priority 为 0 时按 1 处理，空堆返回 NULL，时间片规则与 RR 相同 |

### 实现迭代过程

本模块的实现经历了 3 次迭代，过程如下：

#### 第一次迭代：比较函数与斜堆的约定

**遇到的问题：**

- 问题：第一版提示词只说“按 stride 组成小根堆”，没有给出斜堆的比较约定。按通常的写法，比较函数会直接返回差值 `a->stride - b->stride`。阅读框架的 `skew_heap.h` 发现，`skew_heap_merge` 只在 `comp(a, b) == -1` 时把 a 放在上面。返回其他负数时，堆序不成立，斜堆会退化成按插入顺序取出。

**问题解决策略：**

- 在 [RELY] 中写明 `comp(a, b) == -1` 的判断方式，并在 [SPECIFICATION] 中要求比较函数“必须严格返回 -1/0/1”。

#### 第二次迭代：新进程与回绕

**遇到的问题：**

- 问题：比较时已经用 `(int32_t)(a - b)` 处理了回绕，但这只在“任意两个可运行进程的 stride 之差小于 2³¹”时成立。新进程从 stride 0 开始，长期睡眠的进程 stride 停在过去。系统运行足够久之后，它们和其他进程的差可能超过 2³¹，比较结果就反了；即使没超过，它们也会连续占用 CPU，直到追上其他进程。

**问题解决策略：**

- 增加虚拟时间 `stride_pass`，记录最近一次选中时的最小 stride。在 [SPECIFICATION] 中加入 `stride_enqueue` 的 Case 1：入队时把落后的 stride 抬到 `stride_pass`。并在“功能说明”中证明加入后不变式仍然成立。

#### 第三次迭代：priority 的比例与指导书不同

**遇到的问题：**

- 问题：`make grade` 已经 60/60，但运行 `priority` 时，acc 之比约为 1 : 1.5 : 2 : 2.5 : 3，像是 2:3:4:5:6，而不是 1:2:3:4:5。我们一度怀疑步长或优先级的处理有错。

**问题解决策略：**

- 分别在 2 秒、10 秒、20 秒下实验，并做线性拟合（见“运行结果与验证”）。结果说明实现是正确的：偏差是一个与运行时间无关、约 1～2 次选中的常数，运行时间加长后比例趋于 1:2:3:4:5。
- 把这个结论写进证明（“绝对误差有界”），并在 [SPECIFICATION] 的验收要求中写明“运行时间越长，越接近 1:2:3:4:5”，避免把短时间的偏差误判为错误。

**最终结果：**

经过 3 次迭代，该模块最终：
- ✅ 编译通过（零警告）
- ✅ `make grade` 60/60，RR 与 Stride 两个单元测例都通过
- ✅ `priority` 中 acc 随优先级单调递增，运行 20 秒时扣除常数偏移后的份额为 1.00 : 2.00 : 3.00 : 3.99 : 5.00
- ✅ `make SCHED=rr` 可以切回 RR

**关键改进点总结：**

1. 在 [RELY] 中给出斜堆的比较约定，避免比较函数与库的约定不一致。
2. 在 [SPECIFICATION] 中把溢出处理拆成两部分：带符号差值比较，以及把落后的 stride 抬到虚拟时间，两者共同保证 stride 之差小于 2³¹。
3. 用长时间实验和拟合区分“实现错误”和“理论上允许的有界误差”。
