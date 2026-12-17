#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <sync.h>
#include <sbi.h>
#include <proc.h>
#include <cow.h>

/*
 分发不同类型的中断给不同的handler, 完成上下文切换之后对中断的具体处理，
 例如外设中断要处理外设发来的信息，时钟中断要触发特定的事件。
 中断处理初始化的函数也在这里，主要是把中断向量表(stvec)设置成所有中断都要跳到trapentry.S进行处理。
*/

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* 
idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S
 */
void idt_init(void)
{
    extern void __alltraps(void); //extern void __alltraps(void); 是在 C 中声明一个在其他地方定义的入口符号，对应 trapentry.S 里的标签 , 链接器会把 C 中对 __alltraps 的引用，与汇编中定义的地址关联起

    //约定：若中断前处于S态，sscratch为0
    //若中断前处于U态，sscratch存储内核栈地址
    //那么之后就可以通过sscratch的数值判断是内核态产生的中断还是用户态产生的中断
    //我们现在是内核态所以给sscratch置零

    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps); ////我们保证__alltraps的地址是四字节对齐的，将__alltraps这个符号的地址直接写到stvec寄存器
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf) { return (tf->status & SSTATUS_SPP) != 0;}
// ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-205849.png)

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab6 function1-2 YOUR CODE update interrupt_handler
//lab3 function2 2414099
void interrupt_handler(struct trapframe *tf) 
{
    // 清除 scause 最高位的 Interrupt 标志，保留低位的中断编号
    uintptr_t cause = tf->cause & ~((uintptr_t)1 << (sizeof(uintptr_t) * 8 - 1));

    switch (cause) {
        case IRQ_U_SOFT:
            cprintf("User software interrupt\n");
            break;
        case IRQ_S_SOFT:
            // 就是尝试清除 S 模式软件中断的待处理标志
            // sip：Supervisor Interrupt Pending，记录哪些中断正处于待处理状态
            // SIP_SSIP：sip 中表示 S 模式软件中断待处理的标志位
            clear_csr(sip, SIP_SSIP);
            cprintf("Supervisor software interrupt\n");
            break;
        case IRQ_H_SOFT:
            cprintf("Hypervisor software interrupt\n");
            break;
        case IRQ_M_SOFT:
            cprintf("Machine software interrupt\n");
            break;
        case IRQ_U_TIMER:
            cprintf("User timer interrupt\n");
            break;
        case IRQ_S_TIMER:
            // 设置下一次时钟中断
            clock_set_next_event();
            // 累加时钟中断次数
            ticks++;

            //lab6 function1-2 2411264
            // 【lab6 修改】lab5 在这里每 TICK_NUM 次时钟中断直接置 current->need_resched，相当于把“时间片 = 100 个 tick”写死在中断处理里。
            // lab6 把每一次时钟节拍都交给调度框架：sched_class_proc_tick 对普通进程调用当前调度类的 proc_tick
            // （RR/Stride 在里面扣减 time_slice，扣完置 need_resched），对 idleproc 直接置 need_resched。
            // 中断处理函数本身不关心是哪种调度算法；真正的切换仍在 trap() 返回用户态前（或 cpu_idle 中）调用 schedule()。
            // current 为 NULL 说明 proc_init 还没完成，没有可以计时的进程，只维护 ticks。
            if (current != NULL) {
                sched_class_proc_tick(current);
            }
            break;
        case IRQ_H_TIMER:
            cprintf("Hypervisor timer interrupt\n");
            break;
        case IRQ_M_TIMER:
            cprintf("Machine timer interrupt\n");
            break;
        case IRQ_U_EXT:
            cprintf("User external interrupt\n");
            break;
        case IRQ_S_EXT:
            cprintf("Supervisor external interrupt\n");
            break;
        case IRQ_H_EXT:
            cprintf("Hypervisor external interrupt\n");
            break;
        case IRQ_M_EXT:
            cprintf("Machine external interrupt\n");
            break;
        case IRQ_COP:
            cprintf("Coprocessor interrupt\n");
            break;
        case IRQ_HOST:
            cprintf("Host interrupt\n");
            break;
        default:
            cprintf("Unknown interrupt: cause %lu\n", (unsigned long)cause);
            print_trapframe(tf);
            break;
    }
}

// 【lab6 框架】框架在这里声明了 kernel_execve_ret；沿用 lab5 带 noreturn 属性的声明（定义在 trap/trapentry.S）
void kernel_execve_ret(struct trapframe *tf, uintptr_t kstacktop) __attribute__((noreturn)); // trap/trapentry.S

//lab5 请补充你在lab5中的代码
// 用户进程因异常被杀死前打印一行原因，便于看出是哪个进程、在哪里出的错
static void kill_user_on_fault(struct trapframe *tf, const char *what)
{
    cprintf("%s: pid %d (%s), epc 0x%016lx, tval 0x%016lx, killed.\n", what, current->pid, get_proc_name(current), (unsigned long)tf->epc, (unsigned long)tf->tval);
    do_exit(-E_KILLED);
}

//lab5 function1 2411264 update exception_handler
// 在 lab3 的 exception_handler（非法指令、断点：打印后跳过该指令）基础上，lab5 增加了三类情况：
//   1) CAUSE_USER_ECALL：用户程序用 ecall 发起系统调用 -> epc 前移 4 字节后交给 syscall() 分发；
//   2) 内核里 a7 == 10 的 ebreak：这是 kernel_execve（proc.c）为了“借 trap 返回路径进入用户态”故意制造的，
//      同样走 syscall()（a0 = SYS_exec），然后用 kernel_execve_ret 把改好的 trapframe 搬到内核栈顶、sret 到用户程序；
//   3) 用户态的访存错误、非法指令等：用户程序出错不能拖垮内核，打印原因后 do_exit(-E_KILLED) 结束这个进程；
//      同样的异常若发生在内核态，说明内核自身有 bug，直接 panic。
void exception_handler(struct trapframe *tf) 
{
    // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-211735.png)
    bool in_kernel = trap_in_kernel(tf);
    switch (tf->cause) 
    {
        // 【lab5】用户态系统调用。ecall 指令固定 4 字节，必须先把 epc 指向下一条指令再分发：
        // 一是返回后不会重复执行 ecall；二是 sys_exec 会整体改写 trapframe，之后再改 epc 就改错了对象。
        // 系统调用号和参数由 syscall() 从 current->tf（trap() 已设为本次的 tf）的 a0~a5 中取出，返回值写回 a0。
        case CAUSE_USER_ECALL:
            tf->epc += 4;
            syscall();
            return;

        // 处理非法指令异常和断点异常
        case CAUSE_ILLEGAL_INSTRUCTION:
            if (!in_kernel) kill_user_on_fault(tf, "Illegal instruction"); // 【lab5】用户程序执行了非法指令：结束该进程
            cprintf("Illegal instruction at 0x%016lx\n", (unsigned long)tf->epc);
            break;

        case CAUSE_BREAKPOINT:
            // 【lab5】kernel_execve 约定：在内核态执行 ebreak，且 a7 = 10，表示“请把当前内核线程换成用户程序”。
            // ebreak 也是 4 字节（kernel_execve 里用的是非压缩形式），先前移 epc，再按 a0 = SYS_exec 分发。
            // sys_exec 成功后，tf 已被 load_icode 改成用户程序的入口、用户栈和 SPP=0，
            // kernel_execve_ret 把它搬到内核栈顶并经 __trapret 执行 sret，不再回到这里。
            if (in_kernel && tf->gpr.a7 == 10) 
            {
                tf->epc += 4;
                syscall(); // 按 a0=SYS_exec 分发 , 调用 do_execve. 
                kernel_execve_ret(tf, current->kstack + KSTACKSIZE);
            }
            cprintf("Breakpoint at 0x%016lx\n", (unsigned long)tf->epc);
            break;

        // 【T5 COW】写缺页先交给 do_pgfault：如果写的是 COW 共享页，就复制（或复用）出私有可写页，
        // 直接 return 让出错的那条指令重新执行（不能走到函数末尾跳过指令）。
        // 内核态也可能写到 COW 页（do_wait 写退出码、copy_to_user），所以不区分特权级，只要求当前进程有用户地址空间；
        // do_pgfault 会检查地址落在可写 vma 内、页表项带 PTE_COW，其余情况返回非 0，继续按下面的访存错误处理。
        case CAUSE_STORE_PAGE_FAULT:
            if (current != NULL && current->mm != NULL && do_pgfault(current->mm, tf->cause, tf->tval) == 0)
            {
                return;
            }
            /* fall through */

        // 【lab5】取指、读、写的地址不对齐 / 访问错误 / 缺页。本实验加载用户程序时就把所有页映射好了，
        // 不做按需调页，所以这里出现的都是程序本身的错误访问（例如 faultread 读 0 地址、testbss 越过 bss 末尾写）。
        case CAUSE_MISALIGNED_FETCH:
        case CAUSE_FETCH_ACCESS:
        case CAUSE_MISALIGNED_LOAD:
        case CAUSE_LOAD_ACCESS:
        case CAUSE_MISALIGNED_STORE:
        case CAUSE_STORE_ACCESS:
        case CAUSE_FETCH_PAGE_FAULT:
        case CAUSE_LOAD_PAGE_FAULT:
            if (!in_kernel)  kill_user_on_fault(tf, "Memory access fault");
            print_trapframe(tf);
            panic("unhandled memory access fault in kernel.\n");
            break;
        default:
            print_trapframe(tf);
            if (!in_kernel)   kill_user_on_fault(tf, "Unhandled exception");
            
            return;
    }

    // 修改 tf->epc，让 CPU 跳过发生异常的那条指令
    // RISC-V 常见指令有 16 位和 32 位两种长度。 在本实验范围内，通过指令最低两位判断应该让 epc 增加 2 还是 4。
    uint16_t instruction = *(const volatile uint16_t *)tf->epc;
    if ((instruction & 0x3) == 0x3) tf->epc += 4; // 4 bytes.
    else tf->epc += 2;
    
}

static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0) interrupt_handler(tf);  // interrupts
    else exception_handler(tf); // exceptions
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //trap() 把中断、异常的处理分发给 trap_dispatch()，再由它按 cause 最高位交给 interrupt_handler() 或 exception_handler()
    //current == NULL 说明进程管理还没初始化（proc_init 之前），只做分发，不维护 current->tf
    if (current == NULL) trap_dispatch(tf);
    else
    {
        // 让 current->tf 指向“本次 trap 的 trapframe”（它在内核栈上）。系统调用、exec、fork 都通过 current->tf 读写用户现场。
        // 先把旧值存进 otf：内核里可能嵌套 trap（如处理系统调用时又来时钟中断），处理完要恢复成外层那个
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf); // 这次 trap 是不是在内核态发生的（看 sstatus.SPP）

        trap_dispatch(tf);

        current->tf = otf;

        // 只有“即将回到用户态”才做下面两件事。这里是进程在内核里所有“返回用户态”路径的汇合点：
        // 系统调用返回、时钟中断返回、异常处理完返回都经过这里
        if (!in_kernel)
        {
            // 如果有人对我 kill 过（do_kill 置了 PF_EXITING），在回用户态之前就地退出，
            // 这就是“延迟退出”的落点：被杀的进程不会再多执行一条用户态指令
            if (current->flags & PF_EXITING) do_exit(-E_KILLED);
            // need_resched 为 1（时钟中断到期或 do_yield 请求）时，在这里让出 CPU，实现抢占和主动让出
            if (current->need_resched) schedule();
        }
    }
}

/*
// ![image](../../../.vscode/image-comment/Screenshot-2026-11-05-184130.png)

structure of scause. 
// ![image](../../../.vscode/image-comment/Screenshot-2026-10-29-103218.png)
scause 低 63 位是否完全利用:没有,绝大部分是空的

scause 的 64 位里:

最高位(63)是 Interrupt 标志。
其余 63 位是 Exception Code,但实际有意义的只有最低几位。目前规范里已定义的中断/异常编码最大只到十几(例如 U-mode ecall=8,S-mode ecall=9,指令/load/store 缺页=12/13/15),个别新扩展会到 20 多以上,所以低 5~6 位已经够用。
规范规定:Exception Code 字段是 WLRL(Write Lists, Read Lists, 即"只会出现合法值"),未使用的高位读出来恒为 0。所以我们用 tf->cause 直接比较 CAUSE_* 是安全的(异常最高位为 0,整个值就是编码本身)。
规范这样留空,是为了以后扩展:编码空间留给将来的标准扩展和平台自定义(自定义中断编码从 16 起)。保留高位也使得 RV32 和 RV64 的 scause 布局一致:都是"最高位 + 低位编码",只是中间多出来的零更多。
*/