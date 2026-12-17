## 功能模块二：Round Robin 调度算法

**负责人：** 2414099-李云鹏（lyp）

### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/schedule/default_sched.c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;   // name = "RR_scheduler"
```

**功能说明：**

RR 是调度框架默认的调度类（`default_sched_class`）。它把可运行进程排成一个 FIFO 队列，每个进程一次最多连续运行 `max_time_slice`（5）个时钟节拍。用完时间片就回到队尾，换下一个进程运行。这样所有可运行进程轮流使用 CPU，任何进程都不会被饿死。

#### 1. lab5 与 lab6 中实现不同的函数：`schedule()`

`kern/schedule/sched.c` 的 `schedule()` 在两个实验中都存在，但选择下一个进程的方式完全不同。下面省略了注释。

lab5（遍历全部进程）：

```c
void schedule(void)
{
    bool intr_flag;
    list_entry_t *le, *last;
    struct proc_struct *next = NULL;
    local_intr_save(intr_flag);
    {
        current->need_resched = 0;
        last = (current == idleproc) ? &proc_list : &(current->list_link);
        le = last;
        do
        {
            if ((le = list_next(le)) != &proc_list)
            {
                next = le2proc(le, list_link);
                if (next->state == PROC_RUNNABLE) break;
            }
        } while (le != last);
        if (next == NULL || next->state != PROC_RUNNABLE) next = idleproc;
        next->runs++;
        if (next != current) proc_run(next);
    }
    local_intr_restore(intr_flag);
}
```

lab6（通过调度类操作运行队列）：

```c
void schedule(void)
{
    bool intr_flag;
    struct proc_struct *next;
    local_intr_save(intr_flag);
    {
        current->need_resched = 0;
        if (current->state == PROC_RUNNABLE)
            sched_class_enqueue(current);
        if ((next = sched_class_pick_next()) != NULL)
            sched_class_dequeue(next);
        if (next == NULL)
            next = idleproc;
        next->runs++;
        if (next != current)
            proc_run(next);
    }
    local_intr_restore(intr_flag);
}
```

| 对比项 | lab5 | lab6 |
|---|---|---|
| 候选集合 | 全局进程链表 `proc_list`，所有状态的进程都在里面，要逐个检查 `state` | 运行队列 `rq`，里面只有可运行的进程 |
| 选择规则 | 写死在 `schedule()` 里：从 `current` 的下一个位置开始，找第一个 RUNNABLE 的进程 | 交给 `sched_class->pick_next`，RR、Stride 等各自决定 |
| `current` 的处理 | 不需要特别处理，它一直在 `proc_list` 中 | 仍可运行时先 `enqueue` 放回队列，选中的进程 `dequeue` 取出。正在运行的进程不在队列里 |
| 时间片 | 没有，时钟中断每 100 次置一次 `need_resched` | 由调度类在 `proc_tick` 中维护 `time_slice` |

**为什么要改。** lab6 要支持多种调度算法，`schedule()` 只能保留“什么时候换、怎样换”的通用流程，“换谁”交给调度类。`wakeup_proc()` 也随之改成了“唤醒即入队”（`sched_class_enqueue`）。运行队列就成了可运行进程的唯一来源，`schedule()` 必须从队列里取进程。

**不改会出现什么问题。** lab6 框架实际上没有提供新的 `schedule()`，只在 `sched.c` 末尾留了一个 `//lab4 请补充你在lab4中的代码` 的标记（见 T0 的记录）。如果照标记填回 lab4/lab5 的遍历版本，会出现三个问题：

- 进程被唤醒或创建时都会进入 RR 队列，但 `schedule()` 从不调用 `dequeue`，队列只增不减。
- 进程第二次被唤醒时，`RR_enqueue` 的 `assert(list_empty(&proc->run_link))` 会失败，内核直接 panic。
- 即使去掉断言，选择规则也和调度类无关，换成 Stride 也看不到任何优先级效果。

所以 T0 按调度框架的设计写回了上面的 lab6 版本。

#### 2. RR 各接口的实现

运行队列 `rq->run_list` 是一个带头结点的双向循环链表。头结点之后是队首，头结点之前是队尾：

<p align="center"><img src="../images/T2-rr-queue.png" width="80%"></p>
<p align="center">图 2-1　RR 运行队列的结构与入队、选择的位置</p>

| 接口 | 实现 | 关键点 |
|---|---|---|
| `RR_init` | `list_init(&rq->run_list)`，`proc_num = 0`，`max_time_slice = MAX_TIME_SLICE` | `sched_init` 虽然在调用前设置了 `max_time_slice`，评测却会用一个清零的 `run_queue` 单独测试调度类，所以 `init` 自己设置 |
| `RR_enqueue` | `list_add_before(&rq->run_list, &proc->run_link)` 插到队尾；`proc->rq = rq`；`proc_num++` | 入队前 `assert(list_empty(&proc->run_link))` 防止重复入队。时间片 ≤ 0 或超过上限时补满，还有剩余时保留 |
| `RR_dequeue` | `list_del_init(&proc->run_link)`；`proc_num--` | 用 `list_del_init` 而不是 `list_del`：摘下后节点重新自指，下次入队的断言才成立。入口处断言进程确实在本队列中 |
| `RR_pick_next` | `le = list_next(&rq->run_list)`，`le == &rq->run_list` 时返回 NULL，否则 `le2proc(le, run_link)` | 只返回、不摘下，摘下由 `schedule()` 随后调用的 `dequeue` 完成。返回 NULL 时 `schedule()` 改用 `idleproc` |
| `RR_proc_tick` | `time_slice > 0` 时减 1；为 0 时置 `need_resched = 1` | 只做标记，不在中断里切换。`time_slice` 不会减成负数 |

几个边界情况：

- **空队列**：`pick_next` 返回 NULL，`schedule()` 运行 `idleproc`。`idleproc` 本身不进入队列：`sched_class_enqueue` 跳过了它。它在 `sched_class_proc_tick` 中每个节拍都被置 `need_resched`，有进程变为可运行时，`cpu_idle` 会马上调度。
- **重复入队**：只有不在队列中的进程才会入队。`wakeup_proc` 跳过 `current`，`schedule()` 只把仍可运行的 `current` 放回去，选中的进程马上就 `dequeue`。断言用来尽早发现违反这一约定的代码。
- **时间片无效或耗尽**：入队时 `time_slice <= 0` 或大于上限都补成 `max_time_slice`，保证每次上 CPU 时时间片都在 1～5 之间。时间片耗尽时 `proc_tick` 置 `need_resched`，`trap()` 返回用户态前调用 `schedule()`：当前进程回到队尾，队首进程上 CPU。
- **主动让出后的剩余时间片**：进程在 `do_wait` 中睡眠，或调用 `yield` 时，时间片可能还没用完，再次入队时保留剩余部分。这样睡眠不会让进程得到额外的 CPU 时间。
- **`run_link`、`rq`、`proc_num` 的一致性**：入队时三者同时设置，出队时同时撤销。“进程在队列中”等价于 `!list_empty(&proc->run_link)` 且 `proc->rq == rq`。

#### 3. `make grade` 输出与 QEMU 中的调度现象

<p align="center"><img src="../images/T2-make-grade.png" width="85%"></p>
<p align="center">图 2-2　make grade 结果（60/60）</p>

评测在 `sched_init()` 末尾注入两个单元测例，分别检查 RR 和 Stride 调度类的五个接口，然后运行用户程序 `priority`。最终提交默认使用 Stride（见功能模块三）。要观察 RR，用 `make SCHED=rr` 编译后运行 `priority`：

<p align="center"><img src="../images/T2-rr-priority.png" width="60%"></p>
<p align="center">图 2-3　RR 调度下运行 priority：五个子进程获得几乎相同的 CPU 时间</p>

`priority` 的主进程 fork 5 个子进程，每个子进程给自己设置不同的优先级（1～5），然后不停地累加计数器 `acc`，开机 2 秒后打印 `acc` 并退出。在 RR 下：

- 5 个子进程的 `acc` 分别为 976 000、984 000、980 000、980 000、980 000，相差不到 1%，`sched result: 1 1 1 1 1`。RR 不看优先级，每个进程每轮都运行同样的 5 个 tick。
- 5 个子进程都在 `time 2010` 前后退出。它们交替运行，同时接近 2 秒的截止时间，没有谁先跑完再轮到下一个。

Challenge 1 的 `schedbench` 程序记录了每个作业被调度的次数（`runs`）。在 RR 下，长度为 8、24、4、16 tick 的作业分别被调度 2、5、1、4 次，正好是“长度 ÷ 5 向上取整”，说明作业确实是按 5 tick 的时间片轮流执行的。

#### 4. Round Robin 的优缺点与时间片大小的影响

| | 说明 |
|---|---|
| 优点：公平、不会饥饿 | 每个可运行进程在 (n−1) × 时间片 之内一定能再次得到 CPU |
| 优点：响应快 | 新到达的进程最多等待一轮。`schedbench` 中 RR 的平均响应时间为 9.8 tick，FIFO 为 47.2 tick |
| 优点：实现简单 | 一个链表加一个计数器，所有操作都是 O(1)，不需要预知作业长度 |
| 缺点：平均周转时间不是最优 | 所有作业“齐头并进”，短作业也要和长作业轮流，完成得晚。`schedbench` 场景 1 中 RR 的平均周转时间为 57.6 tick，SJF 为 37.6 tick |
| 缺点：不区分重要程度 | 不支持优先级，`priority` 中设置的优先级不起作用 |
| 缺点：切换开销 | 时间片越小，切换越频繁，保存/恢复上下文、刷新 TLB 的开销越大 |

为了定量观察时间片的影响，在本地副本中把 `MAX_TIME_SLICE` 改成不同的值，在 RR 下运行 `schedbench` 的场景 1（5 个作业同时到达，长度 40、8、24、4、16 tick），结果如下（单位 tick）：

| 时间片 | 平均周转时间 | 平均等待时间 | 平均响应时间 | 调度次数 |
|---:|---:|---:|---:|---:|
| 1 | 58.4 | 40.0 | 2.2 | 97 |
| 2 | 59.8 | 41.4 | 4.2 | 51 |
| 5（默认） | 58.0 | 39.6 | 10.2 | 21 |
| 10 | 58.6 | 40.2 | 17.8 | 12 |
| 20 | 66.6 | 48.2 | 29.8 | 8 |
| 40 | 76.4 | 58.0 | 47.6 | 6 |

- **时间片越小**，响应时间越短（1 tick 时只有 2.2），但调度次数急剧增加（97 次）。这里的统计以 tick 计 CPU 时间，没有把切换本身的开销算进去。真实系统中每次切换还要保存/恢复寄存器、切换页表、冷启动缓存，时间片过小会让这部分开销占据可观的比例。
- **时间片越大**，切换越少，但响应时间迅速变长。时间片达到 40（不小于最长作业）时，每个作业一次就能跑完，RR 退化成 FIFO，响应时间 47.6，与 FIFO 的 47.2 基本相同。
- 平均周转时间在时间片较小时变化不大，时间片接近作业长度时反而变差：长作业 A 排在最前，会先占用一整段时间。
- 一般的取法是让时间片略大于典型的交互操作所需的 CPU 时间：大多数交互进程在一个时间片内就能完成并主动让出，CPU 密集型进程则按时间片轮转。

#### 5. 拓展思考

**让 AI 生成支持优先级的 RR 调度器，提示词要怎样修改。**

- [RELY] 中补充 `lab6_priority` 字段和 `lab6_set_priority` 的语义（0 当作 1，越大越优先）。
- [SPECIFICATION] 中改写 `enqueue`/`pick_next` 的规则。可以选多级队列：每个优先级一条链表，`pick_next` 从最高的非空队列取队首，同一队列内仍按 RR 轮转。也可以选单队列加按优先级伸缩的时间片（`time_slice = base × priority`）。两种方案的语义不同，提示词里要明确选一种。
- 明确“高优先级进程到达时是否抢占当前进程”：如果抢占，`proc_tick` 中还要比较队列中的最高优先级与 `current`。
- 明确防饥饿要求，例如老化：等待超过一定时间就提升优先级，或者定期把所有进程提回最高级。否则低优先级进程可能永远得不到 CPU。
- 给出验证方法：`priority` 程序中各进程的 `acc` 应随优先级单调增加。

Challenge 1 中的 PRIO 调度类就是按“抢占式静态优先级 + 同级轮转”实现的，MLFQ 则是“多级队列 + 降级 + 定期提升”。

**当前实现是否支持多核调度。** 不支持。原因有三个：

- 整个系统只有一个全局运行队列 `__rq`，以及一个全局的 `current`。
- 对运行队列的保护只靠 `local_intr_save` 关本核中断。在多核上，这挡不住其他核同时修改链表。
- `sched_class` 中为 SMP 预留的 `load_balance`、`get_proc` 接口都没有实现。

如果要让 AI 生成多核版本，提示词还要增加以下要求：

1. 每个 CPU 一个运行队列和一个 `current`（per-CPU 变量），`schedule()` 只操作本 CPU 的队列；
2. 运行队列用自旋锁保护，并且规定加锁顺序，例如两个队列间迁移进程时按 CPU 编号加锁，防止死锁；
3. 进程记录所在的 CPU 和亲和性掩码，`wakeup_proc` 决定把进程放进哪个 CPU 的队列；
4. 实现负载均衡：周期性地或在某个 CPU 空闲时，从最忙的队列迁移进程；
5. 唤醒其他 CPU 上的进程后，需要通过核间中断（IPI）通知那个 CPU 重新调度；
6. 验证方法：在 QEMU 中用 `-smp` 启动多核，检查各 CPU 的负载和 `acc` 是否均衡。

### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

<!-- include:T2-rr.prompt.md -->

### 实现迭代过程

本模块的实现经历了 1 次迭代，问题都在生成代码之前核对框架和评测时发现，过程如下：

#### 第一次迭代：生成前核对框架与评测

**遇到的问题：**

- 问题 1：按指导书的描述，`RR_init` 只需要“初始化运行队列”，即链表和进程数。核对评测测例 `tools/test_lab6.c` 时发现，它用一个 `memset` 清零的 `run_queue` 直接调用 `default_sched_class.init`，随后断言 `test_rq.max_time_slice == MAX_TIME_SLICE`。框架的 `sched_init()` 是在调用 `init` 之前设置 `max_time_slice` 的，只初始化链表和进程数的 `init` 过不了这个测例。
- 问题 2：框架的 `sched.c` 里没有调度类版本的 `schedule()`，只有 lab4 的标记（T0 已补上）。生成 RR 之前需要确认 `schedule()` 的调用顺序：先 `enqueue(current)`，再 `pick_next`，然后立即 `dequeue`。否则 `pick_next` 该不该摘下进程、`dequeue` 何时调用都无法确定。
- 问题 3：指导书只要求“时间片无效或耗尽时”正确处理，没有说进程主动让出后再次入队时时间片怎么算。如果每次入队都重置为满时间片，进程睡眠或 yield 回来后，会在一轮里多拿 CPU 时间。

**问题解决策略：**

- 针对问题 1：在 [SPECIFICATION] 中写明 `RR_init` 要“自己设置 `max_time_slice`，不依赖调用者”，并在 [RELY] 的集成约定中列出评测测例的检查项。
- 针对问题 2：在 [RELY] 中写明 `schedule()` 的调用顺序和“正在运行的进程不在队列中”的约定。`pick_next` 只返回不摘下，摘下由 `dequeue` 完成。
- 针对问题 3：在 [SPECIFICATION] 中把 `RR_enqueue` 拆成三个 Case：时间片 ≤ 0 时补满，超过上限时截断，在合法范围内时保留剩余部分。

**最终结果：**

经过 1 次迭代，该模块最终：
- ✅ 编译通过（零警告）
- ✅ `make grade` 60/60，其中 RR Scheduler 单元测例通过
- ✅ `make SCHED=rr` 下运行 `priority`，五个子进程的 acc 相差不到 1%

**关键改进点总结：**

1. 在 [RELY] 中给出评测测例的检查项，以及 `schedule()` 的调用约定。
2. 在 [SPECIFICATION] 中细化时间片的边界情况，并用断言约束“重复入队”和“摘下不在队列中的进程”。
