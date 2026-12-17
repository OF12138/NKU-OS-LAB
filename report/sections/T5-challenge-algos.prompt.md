# T5 Challenge 1：其他基本调度算法与定量对比，最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。共两段：第一段让 AI 实现调度算法并接入内核，第二段让 AI 设计测试程序。

## 提示词一：实现 FIFO、SJF、SRTF、PRIO、MLFQ 五个调度类及调度统计

[PROMPT]

任务：在 ucore lab6 中新增五个调度类，按调度框架的五个接口实现，放在新文件 `code/kern/schedule/sched_basic.c`：

- `fifo_sched_class`：先来先服务，非抢占。
- `sjf_sched_class`：短作业优先，非抢占，按进程声明的预计运行时间选择。
- `srtf_sched_class`：最短剩余时间优先，抢占式。
- `prio_sched_class`：静态优先级，抢占式，同级按时间片轮转。
- `mlfq_sched_class`：多级反馈队列。

为了定量比较，同时在内核中增加以下支持：

- 每个进程的调度统计：到达时刻、第一次运行时刻、结束时刻、实际占用的 CPU 节拍数、被调度次数。
- 三个系统调用：
  - `lab6_set_burst`：声明之后 fork 的子进程的预计运行时间；
  - `lab6_set_delay`：之后 fork 的子进程延迟若干 tick 才到达；
  - `lab6_sched_stat`：查询某个进程的统计，进程退出、被回收后仍能查到。
- 子进程在 fork 时继承父进程的预计运行时间和优先级。

调度类按 `make SCHED=fifo/sjf/srtf/prio/mlfq` 选择（沿用功能模块三的开关：名字 `xxx` 对应 `xxx_sched_class`），默认仍是 Stride。

操作要求：直接修改真实文件，保留现有代码和学习注释，新增代码标注 `【lab6 T5 Challenge 1】` 和学号 2411264。不要修改 RR、Stride 的实现和 `tools/` 下的评测文件。

输出：每个调度类的选择规则、是否抢占、时间片规则，统计字段在哪里记录，以及新增系统调用的编号与语义。

[RELY]

`code/kern/schedule/sched.h`（框架导入提交 `cbe8b77`）：
```c
#define MAX_TIME_SLICE 5

struct sched_class
{
    const char *name;
    void (*init)(struct run_queue *rq);
    void (*enqueue)(struct run_queue *rq, struct proc_struct *proc);
    void (*dequeue)(struct run_queue *rq, struct proc_struct *proc);
    struct proc_struct *(*pick_next)(struct run_queue *rq);
    void (*proc_tick)(struct run_queue *rq, struct proc_struct *proc);
};

struct run_queue
{
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    // For lab6 only
    skew_heap_entry_t *lab6_run_pool;
};
```

`code/kern/process/proc.h`（框架导入提交，只列相关部分）：
```c
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    uint32_t wait_state;                    // waiting state
    struct run_queue *rq;                   // running queue contains Process
    list_entry_t run_link;                  // the entry linked in run queue
    int time_slice;                         // time slice for occupying the CPU
    uint32_t lab6_priority;                 // For lab6 only: the priority of process, set by lab6_set_priority(uint32_t)

#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000 // the wait state could be interrupted
extern list_entry_t proc_list;
```

`code/kern/schedule/sched.c`（功能模块一到三完成后）：
```c
void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}
```
`schedule()` 的流程：`current->need_resched = 0` → 若 `current` 仍可运行则 `enqueue(current)` → `next = pick_next()`，非 NULL 时 `dequeue(next)` → 为 NULL 时用 `idleproc` → `next->runs++` → `proc_run(next)`。`wakeup_proc` 把进程设为 RUNNABLE，`proc != current` 时入队。`sched_init` 用 `sched_class = &SCHED_CLASS;` 选择调度类，Makefile 中 `SCHED=xxx` 传入 `-DSCHED_CLASS=xxx_sched_class`。

`code/kern/process/proc.c` 中 `do_fork` 的末尾（lab5 完成后）：
```c
    local_intr_restore(intr_flag);

    // 6. 资源都就绪后才设为 RUNNABLE，调度器才可能选中它
    wakeup_proc(proc);

    // 7. 父进程得到子 pid（子进程则在 copy_thread 里被设成返回 0）
    ret = proc->pid;
```
`do_exit` 中设置 `current->flags |= PF_EXITING;` 之后，进程即将变为僵尸，PCB 会在父进程 `do_wait` 回收时释放。

`code/kern/syscall/syscall.c` 的系统调用表形式（框架导入提交）：
```c
static int sys_lab6_set_priority(uint64_t arg[]){
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_lab6_set_priority]  sys_lab6_set_priority,
};
```
`code/libs/unistd.h` 中已用编号：`SYS_gettime 17`、`SYS_cowctl 32`（lab5）、`SYS_lab6_set_priority 255`。可用 `copy_to_user(mm, dst, src, len)` 把内核数据复制到用户缓冲区；`ticks`（`kern/driver/clock.h`）是开机以来的时钟节拍数，1 tick = 10 ms。

[GUARANTEE]

```c
// kern/schedule/sched_basic.c
struct sched_class fifo_sched_class;   // name "FIFO_scheduler"
struct sched_class sjf_sched_class;    // name "SJF_scheduler"
struct sched_class srtf_sched_class;   // name "SRTF_scheduler"
struct sched_class prio_sched_class;   // name "PRIO_scheduler"
struct sched_class mlfq_sched_class;   // name "MLFQ_scheduler"
// libs/schedstat.h：内核与用户共用
struct sched_stat { int pid; uint32_t burst, priority, arrive; int32_t first; uint32_t finish, cpu, runs; };
// kern/process/proc.h、proc.c
void lab6_set_burst(uint32_t burst);
void lab6_set_delay(uint32_t delay);
// kern/schedule/sched.h、sched.c
void sched_stat_record(struct proc_struct *proc);
int sched_stat_query(int pid, struct sched_stat *out);
// libs/unistd.h：SYS_lab6_set_delay 252、SYS_lab6_set_burst 253、SYS_lab6_sched_stat 254
// user/libs/ulib.h
void lab6_set_burst(uint32_t burst);
void lab6_set_delay(uint32_t delay);
int lab6_sched_stat(int pid, struct sched_stat *st);
```

[SPECIFICATION]

1. 五个调度类的共同要求
   - Pre-Condition：与 RR 相同。入队的进程不在队列中；正在运行的进程不在队列中；`pick_next` 只返回、不摘下。
   - Post-Condition：入队、出队时维护 `rq`、`proc_num`，出队后 `run_link` 自指；队列为空时 `pick_next` 返回 NULL。
   - Requirements：同等条件下按到达先后（FIFO 顺序）选择；`proc_tick` 只置 `need_resched`，不直接调度。

2. FIFO：`pick_next` 取队首；`proc_tick` 什么也不做（非抢占，进程一直运行到阻塞或退出）。

3. SJF：`pick_next` 选声明的运行时间 `sched_burst` 最小的进程，0（未声明）视为无穷大；非抢占。

4. SRTF：按剩余时间 `sched_burst - sched_cpu` 选最小者（已超出声明时按 1 计，未声明视为无穷大）。`proc_tick` 中，队列里有剩余时间比当前进程更短的进程时置 `need_resched`。

5. PRIO：选 `lab6_priority` 最大的进程，同优先级按到达顺序；每个进程的时间片为 `MAX_TIME_SLICE`，用完让出（同级轮转）。队列中有更高优先级的进程时，下一个节拍抢占。
   - Case 1：这里不做老化，低优先级进程可能饥饿，在报告中讨论。

6. MLFQ：3 级队列，第 i 级的时间片为 2ⁱ⁺¹ 个 tick（2/4/8）。
   - 新进程进入第 0 级。
   - 用完整个时间片就降一级（最低级不再降）；时间片没用完就让出的，保持级别和剩余时间片。
   - 高级别队列非空时，低级别的当前进程在下一个节拍被抢占。
   - 每 100 个节拍把所有进程提回第 0 级，避免饥饿。

7. 调度统计
   - 到达时刻：`do_fork` 中在 `wakeup_proc` 之前记为 `ticks`。
   - 第一次运行时刻：`schedule()` 第一次选中时记录，初值 -1。
   - CPU 节拍：`sched_class_proc_tick` 中给非 idle 的 `current` 加 1。
   - 被调度次数：沿用 `runs`。
   - 结束时刻：`do_exit` 在设置 `PF_EXITING` 后调用 `sched_stat_record`，把统计存进一张 32 项的环形表，PCB 释放后仍可查。
   - `sched_stat_query(pid)`：pid 为 0 时返回当前进程的实时统计；否则从最新的记录往回找（pid 会被复用），找不到返回 -1。

8. 继承与延迟到达
   - 子进程在 fork 时继承父进程的 `sched_burst` 和 `lab6_priority`：PRIO 等算法第一次选择时就要用到优先级，不能等子进程运行后再设置。
   - 父进程的 `sched_delay > 0` 时，子进程不调用 `wakeup_proc`，而是进入 `PROC_SLEEPING`，`wait_state = WT_TIMER`（新定义，带 `WT_INTERRUPTED` 位），记下唤醒时刻 `ticks + delay`。
   - 每个时钟节拍在调用调度类的 `proc_tick` 之前遍历 `proc_list`，唤醒到点的进程，并把唤醒时刻记为到达时刻。
   - Requirements：不依赖子进程自己睡眠。在非抢占算法下，子进程可能根本轮不到 CPU 去调用睡眠。

9. 验证：`make` 无警告；默认（Stride）`make grade` 仍为 60/60；每种 `SCHED` 下都能完整运行测试程序。

## 提示词二：设计调度算法对比测试程序 schedbench

[PROMPT]

任务：编写用户程序 `code/user/schedbench.c`，在同一组负载下测量各调度算法的平均周转时间、平均等待时间、平均响应时间和总调度次数，用于 `make SCHED=<算法> build-schedbench && make qemu` 逐个对比。直接新建该文件（Makefile 会自动编译 `user/` 下的程序），不修改其他用户程序。输出：程序结构、负载设计的理由，以及各指标的计算公式。

[RELY]

提示词一实现的用户接口（`user/libs/ulib.h`、`libs/schedstat.h`）：
```c
void lab6_setpriority(uint32_t priority);
void lab6_set_burst(uint32_t burst);   // 之后 fork 的子进程的预计运行时间（tick），子进程继承
void lab6_set_delay(uint32_t delay);   // 之后 fork 的子进程延迟 delay 个 tick 才到达；0 表示立即到达
int lab6_sched_stat(int pid, struct sched_stat *st);   // pid 为 0 查自己的实时统计；成功返回 0
struct sched_stat {
    int pid;
    uint32_t burst;
    uint32_t priority;
    uint32_t arrive;
    int32_t first;     // -1 表示还没运行过
    uint32_t finish;   // 进程还在运行时为 0
    uint32_t cpu;
    uint32_t runs;
};
int fork(void);
int waitpid(int pid, int *store);
void __noreturn exit(int error_code);
```
其他约定：
- 优先级会被子进程继承，所以父进程要在 fork 前设置；
- 统计中的时间单位为 tick；
- ucore 的 `cprintf` 不支持浮点数；
- 一个用户程序运行时，内核同时只能保存最近 32 个已退出进程的统计。

[GUARANTEE]

```c
int main(void);   // 依次运行两个场景，各打印一张逐作业的统计表和一行平均值，最后打印 "schedbench pass."
```

[SPECIFICATION]

1. 负载：5 个 CPU 密集型作业 A～E，运行时间 40、8、24、4、16 tick，优先级 3、1、5、2、4。
   - 最长的 A 排在最前，用来体现 FIFO 的护航效应；
   - 优先级与长度无关，以便区分 PRIO 与 SJF。

2. 作业：fork 前父进程依次调用 `lab6_set_burst`、`lab6_setpriority`、`lab6_set_delay` 设置参数。子进程循环计算，每 2000 次空转后用 `lab6_sched_stat(0)` 查询自己已用的 CPU 节拍，达到声明的运行时间就退出。
   - Requirements：以内核统计的 CPU 时间为准，不用墙上时间，被抢占和等待都不影响作业的工作量。

3. 场景 1：5 个作业在同一时刻到达（delay 全为 0）。场景 2：到达延迟为 0、6、10、14、20 tick，A 先到并开始运行，较短的作业陆续到达。

4. 指标：
   - 周转时间 = finish − arrive；
   - 等待时间 = 周转时间 − cpu；
   - 响应时间 = first − arrive；
   - 调度次数 = runs。
   平均值用整数运算保留一位小数（乘 10 再除）。

5. 每个场景结束后恢复父进程的 burst 和 delay 为 0；用 `waitpid` 等待全部子进程，再逐个查询统计。查询失败时 `panic`。
