### 任务三：理解调度器框架的实现

**负责人：** 2413074-刘昀皓（nagilix）

#### 1. 调度类结构体 `struct sched_class`

```c
struct sched_class {
    const char *name;
    void (*init)(struct run_queue *rq);
    void (*enqueue)(struct run_queue *rq, struct proc_struct *proc);
    void (*dequeue)(struct run_queue *rq, struct proc_struct *proc);
    struct proc_struct *(*pick_next)(struct run_queue *rq);
    void (*proc_tick)(struct run_queue *rq, struct proc_struct *proc);
};
```

| 成员 | 作用 | 调用时机（调用者） |
|---|---|---|
| `name` | 调度类的名字，用于输出 | `sched_init` 打印 `sched class: ...` |
| `init` | 初始化运行队列：空链表或空堆，进程数清零，设置最大时间片 | 开机时 `sched_init` 调用一次 |
| `enqueue` | 把一个可运行进程放进运行队列，并按算法设置它的时间片、stride 等 | `wakeup_proc` 中，进程被创建或唤醒时（`proc != current`）；`schedule` 中，当前进程仍可运行时，先把它放回队列 |
| `dequeue` | 把进程从运行队列中取出 | `schedule` 中，`pick_next` 选出的进程马上要运行，先取出 |
| `pick_next` | 按算法从队列中选出下一个要运行的进程，只返回、不摘下；队列为空时返回 NULL | `schedule` 中 |
| `proc_tick` | 时钟节拍到来时更新当前进程的调度信息（时间片、vruntime 等），需要换进程时置 `need_resched` | 时钟中断 → `sched_class_proc_tick`，当前进程不是 idle 时调用 |

框架没有直接调用这些函数指针，而是包了一层 `sched_class_enqueue/dequeue/pick_next/proc_tick`，统一处理 `idleproc`：

- idle 不进入运行队列，入队时跳过；
- idle 运行时每个节拍直接置 `need_resched`，有别的进程可运行时尽快切走。

**为什么用函数指针。** 这是 C 语言中“接口与实现分离”的写法，相当于面向对象中的抽象类（Linux 的 `struct sched_class` 也是这样）。

- 调度器框架只负责“什么时候调度、怎样切换”：中断、唤醒、睡眠、上下文切换。它只通过这 5 个接口与算法交互。
- 具体算法只负责“选谁、怎样排队、时间片怎么算”。
- 换算法时，框架的代码一行都不用改，只需要让 `sched_class` 指向另一个结构体。RR、Stride，以及 Challenge 中的 FIFO、SJF、SRTF、PRIO、MLFQ、CFS 共 8 个调度类，都共用同一个 `schedule()`。
- 如果写成固定的调度函数，每换一种算法都要改 `schedule()`、`wakeup_proc()`、时钟中断三处。各算法的数据结构（链表、堆、多级队列）也会混在框架代码里。
- 函数指针还允许在运行时切换，或在多核上让不同的 CPU 使用不同的类。Linux 中更是有多个调度类按优先级串成一条链：stop、deadline、rt、fair、idle。

#### 2. 运行队列结构体 `struct run_queue`：lab5 与 lab6 的差异

lab5 中**没有**运行队列。`sched.h` 中只有 `schedule()` 和 `wakeup_proc()` 两个声明，“可运行进程的集合”就是全局进程链表 `proc_list`。`schedule()` 每次从 `current` 开始遍历它，找到第一个状态为 `PROC_RUNNABLE` 的进程。lab6 新增了：

```c
struct run_queue {
    list_entry_t run_list;              // 链表形式的队列（RR 等使用）
    unsigned int proc_num;              // 队列中的进程数
    int max_time_slice;                 // 最大时间片
    skew_heap_entry_t *lab6_run_pool;   // 斜堆形式的队列（Stride 使用），堆顶指针
};
```

`struct proc_struct` 中也相应增加了 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`。

| 对比项 | lab5 | lab6 |
|---|---|---|
| 可运行进程放在哪里 | `proc_list`，所有状态的进程混在一起 | 运行队列中只有可运行且不在运行的进程 |
| 选择开销 | 每次遍历全部进程，O(N)，N 为进程总数 | 由调度类决定：RR 取队首 O(1)，Stride 取堆顶 O(1)、维护 O(log n) |
| 时间片 | 没有 | `max_time_slice` 和 `proc->time_slice` |
| 选择顺序 | 写死为“从 `current` 往后找” | 由调度类决定 |

**为什么同时支持链表和斜堆。** 不同的算法需要不同的数据结构：

- RR、FIFO 只需要“队尾进、队首出”，链表最合适，所有操作都是 O(1)。
- Stride 每次要取 stride 最小的进程。用链表需要 O(n) 扫描，用斜堆则取最小 O(1)，插入、删除均摊 O(log n)。斜堆是可合并堆，插入和删除都通过“合并”完成，代码很短，也不需要像红黑树那样维护颜色和旋转。

两种结构同时放在 `run_queue` 中，每个调度类各取所需：RR 只用 `run_list`，Stride 只用 `lab6_run_pool`。进程中也同时有 `run_link` 和 `lab6_run_pool` 两个节点，切换算法时不需要改动数据结构的定义。我们在 Challenge 中实现 CFS 时，直接复用了斜堆（以 vruntime 为键），也说明了这种设计的好处。代价是结构体中总有一部分字段用不到。

#### 3. 调度器框架函数的变化

**`sched_init()`（lab6 新增）。**

- 设置 `sched_class = &default_sched_class`（我们改成了按编译开关选择，见第 6 项）；
- 让 `rq` 指向静态的 `__rq`，设置 `max_time_slice = MAX_TIME_SLICE`；
- 调用 `sched_class->init(rq)`，最后打印调度类的名字。

框架只知道“有一个调度类、有一个运行队列”，具体是哪种算法、队列怎样组织，都由 `init` 决定。

**`wakeup_proc()`。** lab5 中只做状态转换：把状态设为 `PROC_RUNNABLE`，清零 `wait_state`。被唤醒的进程要等 `schedule()` 遍历 `proc_list` 时才会被发现。lab6 在同一位置加了一句：

```c
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
```

“变为可运行”和“进入运行队列”成了同一件事，运行队列成为可运行进程的唯一来源。`proc == current` 时不入队：当前进程正在运行，它会在 `schedule()` 中被放回队列。

**`schedule()`。** lab6 框架删去了 `schedule()`，只留下 `//lab4 请补充你在lab4中的代码` 的标记，补回 lab4 的遍历版本是不能工作的（功能模块二对比了两个版本）。我们按调度框架改写为：

1. 关中断，清除 `current->need_resched`；
2. 当前进程仍为 RUNNABLE（被抢占或主动 yield）时，`enqueue` 放回队列；已经睡眠或退出的不放回；
3. `next = pick_next()`；不为 NULL 时 `dequeue(next)`，为 NULL 时运行 `idleproc`；
4. `next->runs++`，`next != current` 时 `proc_run(next)` 切换。

**如何解耦。** 三个函数中，与“算法”有关的只有调度类的接口调用，与“机制”有关的部分（关中断、改状态、维护 `need_resched`、切换页表和上下文）都留在框架中。调度类不知道进程什么时候睡眠、怎样切换；框架也不知道队列是怎样排序的。两边只靠 5 个接口和“正在运行的进程不在队列中”这一约定联系。

#### 4. 调度类的初始化流程

从内核启动到调度器开始工作的过程：

1. `entry.S` 中的 `kern_entry`：建立 Sv39 页表，跳到 `kern_init`。
2. `kern_init` 依次初始化：`cons_init`（控制台）→ `dtb_init`（设备树）→ `pmm_init`（物理内存）→ `pic_init`、`idt_init`（中断）→ `vmm_init`（虚拟内存）。
3. **`sched_init()`**：`sched_class` 指向调度类结构体（框架为 `default_sched_class`），`rq` 指向 `__rq`，设置最大时间片，调用 `sched_class->init(rq)` 初始化空队列，打印 `sched class: RR_scheduler`（我们的默认构建打印 `stride_scheduler`）。
4. **`proc_init()`**：创建 `idleproc`（pid 0，`need_resched = 1`），再用 `kernel_thread` 创建 `initproc`。`do_fork` 末尾的 `wakeup_proc(initproc)` 会调用 `sched_class->enqueue`，所以 `sched_init` 必须在 `proc_init` 之前执行，否则这时 `sched_class` 还是空指针。
5. `clock_init()` 设置第一次时钟中断，`intr_enable()` 打开中断。
6. `cpu_idle()`：idle 的 `need_resched` 为 1，第一次循环就调用 `schedule()`。`pick_next` 选出 `initproc`，调度器开始运转。

**`default_sched_class` 怎样与框架建立关联。**

- `default_sched.c` 中定义了全局结构体 `struct sched_class default_sched_class = { .name = "RR_scheduler", .init = RR_init, ... }`，用指定初始化器把 5 个函数填进去。各函数是 `static` 的，外部只能通过这个结构体访问。
- `default_sched.h` 用 `extern` 声明它，`sched.c` 包含这个头文件。
- `sched_init` 把它的地址赋给静态指针 `sched_class`。
- 此后所有调度操作都经过 `sched_class->xxx`。关联只发生在 `sched_init` 的一次赋值中。

#### 5. 进程调度流程与 `need_resched`

<p align="center"><img src="../images/T4-sched-flow.png" width="95%"></p>
<p align="center">图 1-1　lab6 的进程调度流程：时钟中断、proc_tick、need_resched 与 schedule() 中调度类接口的调用顺序</p>

以 RR 为例，一次时间片轮转的完整过程：

1. 用户进程 A 运行中，时钟中断到来，进入 `trap()` → `interrupt_handler()` 的 `IRQ_S_TIMER` 分支。设置下一次时钟事件，`ticks++`，调用 `sched_class_proc_tick(current)`。
2. `RR_proc_tick` 把 A 的 `time_slice` 减 1。减到 0 时置 `A->need_resched = 1`，否则什么也不做。
3. 中断处理完毕，`trap()` 返回前检查：中断来自用户态并且 `need_resched` 为 1，就调用 `schedule()`。
4. `schedule()` 关中断，清除 `need_resched`。A 仍为 RUNNABLE，`enqueue` 放回队尾，时间片补满。`pick_next` 取出队首进程 B，`dequeue` 把它摘下。`proc_run(B)` 切换页表和上下文。
5. B 从它上次让出 CPU 的地方继续执行，沿着它自己的 `trap()` 返回路径回到用户态。

进程主动放弃 CPU 时（`do_wait` 等子进程、`do_exit`、`do_yield`），也会直接或间接调用 `schedule()`。这时当前进程的状态已经不是 RUNNABLE，不会被放回队列。被唤醒时，再由 `wakeup_proc` 入队。

**`need_resched` 的作用。** 它是“需要重新调度”的请求标志，把“决定要调度”和“真正执行调度”分开：

- **不能在中断处理的任意位置切换。** 时钟中断可能发生在内核关键代码中（例如正在修改链表）。`proc_tick` 只置标志，等到安全的时机再切换：`trap()` 返回用户态之前（只在 `!in_kernel` 时检查，所以 ucore 的内核态不可抢占），或者 idle 的循环中。
- **多个事件合并成一次调度。** 同一次中断中可能有多处需要重新调度，例如时间片用完，同时 CFS 的唤醒抢占也置了标志，最后只调用一次 `schedule()`。
- **调度类与框架之间的统一信号。** 各种算法的抢占条件不同：RR、Stride 看时间片；SRTF 看剩余时间；PRIO、MLFQ 看更高级别的队列；CFS 看 vruntime 的差。但它们都只需要置 `need_resched`，不必知道切换怎样完成。
- `idleproc` 的 `need_resched` 在 `proc_init` 中被置 1，`sched_class_proc_tick` 对 idle 也总是置 1，所以 idle 一有机会就让出 CPU。

#### 6. 调度算法的切换机制

**添加一个新的调度算法需要修改的代码**（以 Stride 和我们在 Challenge 中添加的算法为例）：

1. 新建（或填写）一个源文件，实现 5 个接口，定义 `struct sched_class xxx_sched_class`。例如 `default_sched_stride.c` 中的 `stride_sched_class`、`sched_basic.c` 中的 5 个类、`sched_cfs.c` 中的 `cfs_sched_class`。
2. 在 `default_sched.h` 中加一行 `extern struct sched_class xxx_sched_class;`。
3. 在 `sched_init()` 中把 `sched_class` 指向它。
4. 如果算法需要新的进程字段（Stride 的 `lab6_stride`、CFS 的 `cfs_vruntime`），在 `struct proc_struct` 中增加，并在 `alloc_proc` 中初始化。
5. 如果算法需要用户提供信息（优先级、预计运行时间），增加系统调用，例如 `lab6_set_priority`、Challenge 1 的 `lab6_set_burst`。

Makefile 会自动编译 `kern/schedule/` 下的所有 `.c` 文件，不需要改。`schedule()`、`wakeup_proc()`、时钟中断处理都不用改。

为了让多种算法并存，我们把第 3 步改成了编译时选择：

- `sched.c` 中写 `sched_class = &SCHED_CLASS;`，宏未定义时取 `default_sched_class`；
- Makefile 增加开关 `SCHED ?= stride`：`make SCHED=rr` 选择 RR，`make SCHED=xxx` 选择 `xxx_sched_class`。

这样添加算法时，连 `sched_init` 都不用改，按命名约定定义结构体即可。

**为什么便于切换。**

- 算法与机制之间只有 5 个接口，接口的语义和调用时机由框架固定，一个算法只要实现了它们就能接入。
- 每个算法的状态都封装在自己的文件里：队列结构、全局变量（如 Stride 的 `stride_pass`、CFS 的 `min_vruntime`）都是 `static` 的，互不干扰。
- 运行队列和进程中预留了多种数据结构的节点，新算法通常不需要改动公共结构。

实际上，我们在不改动 `schedule()` 的前提下先后接入了 8 个调度类。每个调度类在 `priority` 和 `schedbench` 下的行为都符合预期，`make grade` 也始终保持 60/60。
