#ifndef __KERN_PROCESS_PROC_H__
#define __KERN_PROCESS_PROC_H__

#include <defs.h>
#include <list.h>
#include <trap.h>
#include <memlayout.h>
#include <skew_heap.h>

// process's state in his life cycle
/*
须知：uCore 中的进程状态

在 uCore 操作系统中，进程在其生命周期中会经历四种基本状态：

PROC_UNINIT（未初始化）：进程控制块刚被创建，尚未完成初始化
PROC_RUNNABLE（就绪/运行）：进程已准备好运行，可能正在等待 CPU 或正在 CPU 上执行
PROC_SLEEPING（睡眠/阻塞）：进程因等待某个事件或资源而暂时无法执行
PROC_ZOMBIE（僵尸）：进程已执行完毕，等待父进程回收其资源
在 schedule 函数中，只有处于 PROC_RUNNABLE 状态的进程才会被选中执行。进程状态的切换将在后续章节详细介绍。
*/
enum proc_state
{
    PROC_UNINIT = 0, // uninitialized
    PROC_SLEEPING,   // sleeping
    PROC_RUNNABLE,   // runnable(maybe running)
    PROC_ZOMBIE,     // almost dead, and wait parent proc to reclaim his resource
};

/*
进程上下文, 直观地理解，可以先把它看作把所有寄存器的值都保存到内存里，稍后再原样恢复回寄存器。等该进程再次被调度时，再把这些值恢复回去，这个过程就叫做上下文的保存与恢复。实际实现中，为了避免不必要的开销，我们并不真的保存所有寄存器，而只保存足以恢复执行现场的那一部分。
*/
struct context
{
    uintptr_t ra;
    uintptr_t sp;
    uintptr_t s0;
    uintptr_t s1;
    uintptr_t s2;
    uintptr_t s3;
    uintptr_t s4;
    uintptr_t s5;
    uintptr_t s6;
    uintptr_t s7;
    uintptr_t s8;
    uintptr_t s9;
    uintptr_t s10;
    uintptr_t s11;
};

#define PROC_NAME_LEN 15
#define MAX_PROCESS 4096
#define MAX_PID (MAX_PROCESS * 2)

extern list_entry_t proc_list;

//进程管理信息
struct proc_struct 
{
    enum proc_state state;                  // Process state
    int pid;                                // Process ID
    int runs;                               // the running times of Proces
    uintptr_t kstack;                       // Process kernel stack
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct proc_struct *parent;             // the parent process
    struct mm_struct *mm;                   // Process's memory management field
    struct context context;                 // Switch here to run process
    struct trapframe *tf;                   // Trap frame for current interrupt
    uintptr_t pgdir;                        // the base addr of Page Directroy Table(PDT)。pgdir 字段保存的就是每个进程的页表根节点的物理地址。当进行进程切换时，内核需要将下一个要运行进程的 pgdir 值加载到 satp 寄存器中，这样才能正确地切换到新的地址空间。
    uint32_t flags;                         // Process flag
    char name[PROC_NAME_LEN + 1];           // Process name
    list_entry_t list_link;                 // Process link list
    list_entry_t hash_link;                 // Process hash list
    
    int exit_code;                          // exit code (be sent to parent proc)。退出码：进程“怎么结束的”。do_exit 写入，父进程 do_wait 读走（正常 exit(n) 为 n，被杀为 -E_KILLED）
    uint32_t wait_state;                    // waiting state。等待码：进程“在等什么”。0 = 没在等；do_wait 睡眠时设为 WT_CHILD；wakeup_proc 唤醒时清零
    struct proc_struct *cptr, *yptr, *optr; // relations between processes
    struct run_queue *rq;                   // running queue contains Process
    list_entry_t run_link;                  // the entry linked in run queue
    int time_slice;                         // time slice for occupying the CPU
    skew_heap_entry_t lab6_run_pool;        // For lab6 only: the entry in the run pool
    uint32_t lab6_stride;                   // For lab6 only: the current stride of the process
    uint32_t lab6_priority;                 // For lab6 only: the priority of process, set by lab6_set_priority(uint32_t)
    // 【lab6 T5 Challenge 1】其他基本调度算法与调度统计用的字段，含义见 libs/schedstat.h
    uint32_t sched_burst;                   // 预计运行时间（tick），SJF/SRTF 按它排序；0 表示未知。fork 时子进程继承父进程的值
    uint32_t sched_cpu;                     // 已经占用 CPU 的 tick 数（sched_class_proc_tick 累加）
    uint32_t sched_arrive;                  // 到达（变为可运行）的时刻
    int32_t sched_first;                    // 第一次被调度的时刻，-1 表示还没运行过
    uint32_t sched_level;                   // MLFQ 中所在的队列级别，0 最高
    uint32_t sched_delay;                   // 本进程之后 fork 的子进程“延迟多少 tick 到达”（lab6_set_delay 设置，只影响子进程）
    uint32_t sched_wake;                    // 延迟到达的子进程在哪个 tick 被唤醒（wait_state == WT_TIMER 时有效）
    uint64_t cfs_vruntime;                  // 【lab6 T6 Challenge 2】CFS 的虚拟运行时间（纳秒），按权重折算后的已用 CPU 时间
    // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-162824.png)
};

/*
常见标志位说明（proc_struct 里有三个“位”性质的字段，别混淆）：

1) flags —— 进程标志（PF_ = Process Flag），是“位掩码”，每一位一个独立开关，用 | 置位、& 检测：
   PF_EXITING (0x1)：进程“正在退出”。
     - 谁置位：do_kill（别人要杀它，只贴标志不动手）；do_exit（自己已变僵尸）。
     - 谁检查：trap() 回用户态前，看到它就 do_exit(-E_KILLED)；do_wait 睡醒后也检查；
       do_kill 看到已置位就返回 -E_KILLED，不重复处理。
   （uCore 原版只定义了这一位，其余 31 位暂时没用。）

2) wait_state —— 等待码（WT_ = Wait Type），记录进程睡眠时“在等什么”，平时为 0：
   WT_CHILD       (0x80000001)：在 do_wait 里等子进程退出。低位 0x1 表示“等子进程”这一种原因，
                                 高位 WT_INTERRUPTED 表示“这个等待可以被打断”。
   WT_INTERRUPTED (0x80000000)：本身不是一种原因，而是“可被打断”修饰位。
     - 子进程 do_exit 时，用 wait_state == WT_CHILD 判断父进程是不是在等它，是就 wakeup_proc。
     - do_kill 时，用 wait_state & WT_INTERRUPTED 判断目标是不是可被打断的睡眠，是就叫醒它，
       让它醒来后看到 PF_EXITING 而退出；若没有这一位（不可打断的睡眠），kill 不会唤醒它。
     - wakeup_proc 唤醒进程时把 wait_state 清零。
   本实验只有 WT_CHILD 一种等待原因；后续实验加入信号量、等待队列后会有更多 WT_ 值。

3) state —— 进程状态（enum proc_state，见上面），是“枚举”而不是位掩码：同一时刻只能是其中一种。
   与上面的关系：state 回答“能不能被调度”，wait_state 回答“睡着的话在等什么”，
   flags 回答“有没有被要求/已经开始退出”。例如 do_wait 睡眠时 state = PROC_SLEEPING 且 wait_state = WT_CHILD。

其他地方定义、但常和进程一起出现的标志（只列出位置，含义见各自文件）：
   - CLONE_VM / CLONE_THREAD（libs/unistd.h）：do_fork 的 clone_flags 参数。CLONE_VM = 子进程与父进程共享同一个 mm。
   - SSTATUS_SPP / SSTATUS_SPIE / SSTATUS_SUM（libs/riscv.h）：保存在 tf->status 里，决定 trap 前的特权级、
     sret 后是否开中断、S 态能否访问用户页。
   - E_KILLED 等 E_ 前缀（libs/error.h）：错误码，不是标志位；-E_KILLED 作为退出码表示“被杀死”。
*/
#define PF_EXITING 0x00000001 // getting shutdown

#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000 // the wait state could be interrupted
// 【lab6 T5 Challenge 1】延迟到达：子进程创建后先睡到 sched_wake 时刻，由时钟中断唤醒（见 sched.c 的 sched_timer_wakeup）
#define WT_TIMER (0x00000002 | WT_INTERRUPTED)

// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-114040.png)

#define le2proc(le, member) \
    to_struct((le), struct proc_struct, member)

extern struct proc_struct *idleproc, *initproc, *current;

void proc_init(void);
void proc_run(struct proc_struct *proc);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);

char *set_proc_name(struct proc_struct *proc, const char *name);
char *get_proc_name(struct proc_struct *proc);
void cpu_idle(void) __attribute__((noreturn));

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority);
// 【lab6 T5 Challenge 1】声明预计运行时间（tick），fork 时子进程继承
void lab6_set_burst(uint32_t burst);
// 【lab6 T5 Challenge 1】之后 fork 的子进程延迟 delay 个 tick 才到达（变为可运行）
void lab6_set_delay(uint32_t delay);

struct proc_struct *find_proc(int pid);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_exit(int error_code);
int do_yield(void);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_kill(int pid);
#endif /* !__KERN_PROCESS_PROC_H__ */



// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-171027.png)


// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-171149.png)

