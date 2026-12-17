#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <clock.h>
#include <error.h>
#include <cow.h>
#include <sched.h>
#include <vmm.h>
#include <schedstat.h> // 【lab6 T5】调度统计

//lab5 请补充你在lab5中的代码
/*
系统调用的内核侧：用户程序（user/libs/syscall.c）把系统调用号放进 a0、参数放进 a1~a5 后执行 ecall，
trap -> exception_handler(CAUSE_USER_ECALL) -> syscall()，由 syscall() 按调用号查下面的分发表 syscalls[]，
调用对应的 sys_* 函数，再把返回值写回 trapframe 的 a0，sret 后用户程序就从 a0 拿到结果。
****
每个 sys_* 只负责把 arg[] 里的原始 64 位参数还原成正确的类型，真正的工作交给 proc.c 的 do_* 函数。
*/

//lab5 function1 2411264
// 各个 sys_* 函数。它们必须定义在下面的分发表 syscalls[] 之前（分发表的初始化要用到函数名）。
// 参数 arg[0..4] 依次是用户态的 a1~a5。

// sys_exit(error_code)：结束当前进程，不返回
static int sys_exit(uint64_t arg[]) 
{
    int error_code = (int)arg[0];
    return do_exit(error_code);
}

// sys_fork()：复制当前进程。子进程的用户栈指针沿用父进程 trap 时的 sp，trapframe 以父进程的为模板，
// 所以子进程从 fork 的 ecall 之后继续执行，只是 a0 被 copy_thread 改成了 0
static int sys_fork(uint64_t arg[]) 
{
    struct trapframe *tf = current->tf;
    uintptr_t stack = tf->gpr.sp;
    return do_fork(0, stack, tf);
}

// sys_wait(pid, store)：等待子进程退出并回收；pid 为 0 表示任意子进程，store 非空时写回退出码
// （store 是用户指针，do_wait 会先用 user_mem_check 检查它可写）
static int sys_wait(uint64_t arg[]) 
{
    int pid = (int)arg[0];
    int *store = (int *)arg[1];
    return do_wait(pid, store);
}

// sys_exec(name, len, binary, size)：用 binary 处的 ELF 映像替换当前进程的地址空间
// （name 是用户/内核指针，do_execve 会检查）
static int sys_exec(uint64_t arg[]) 
{
    const char *name = (const char *)arg[0];
    size_t len = (size_t)arg[1];
    unsigned char *binary = (unsigned char *)arg[2];
    size_t size = (size_t)arg[3];
    return do_execve(name, len, binary, size);
}

// sys_yield()：主动让出 CPU
static int sys_yield(uint64_t arg[]) 
{
    return do_yield();
}

// sys_kill(pid)：给进程 pid 打上 PF_EXITING 标记，它下次从内核返回用户态时退出
static int sys_kill(uint64_t arg[]) 
{
    int pid = (int)arg[0];
    return do_kill(pid);
}

// sys_getpid()：返回当前进程的 pid
static int sys_getpid(uint64_t arg[]) 
{
    return current->pid;
}

// sys_putc(c)：用户态不能直接调用 SBI 输出字符，由内核代为输出一个字符
static int sys_putc(uint64_t arg[]) 
{
    int c = (int)arg[0];
    cputchar(c);
    return 0;
}

//lab5 function1 2414099
// Sv39 页表只读遍历：R/W/X 非零即叶子（也包含大页），否则进入下一级。
// 只访问内核维护的有效页表，不分配页、不改变映射；高地址按 bit 38 符号扩展。
static void print_pgdir_level(pde_t *table, int level, uintptr_t base) 
{
    // 遍历当前页表的每一项
    for (size_t i = 0; i < NPDEENTRY; i++) {
        pte_t entry = table[i];
        // 无效项 → 跳过
        if (!(entry & PTE_V)) {
            continue;
        }
        // 逐级拼出虚拟地址
        uintptr_t va = base | ((uintptr_t)i << (PGSHIFT + 9 * level));
        // 叶子项 → 打印虚拟地址、物理地址、映射大小、权限
        if (entry & (PTE_R | PTE_W | PTE_X)) {
            uintptr_t canonical = va;
            // 把拼出的 39 位地址扩展为正确的 64 位地址
            if (va & ((uintptr_t)1 << 38)) {
                canonical |= ~(((uintptr_t)1 << 39) - 1);
            }
            // 打印映射信息
            cprintf("  L%d va=%016lx pa=%016lx size=%08lx %c%c%c%c\n",
                    level, (unsigned long)canonical, (unsigned long)PTE_ADDR(entry),
                    (unsigned long)((uintptr_t)1 << (PGSHIFT + 9 * level)),
                    entry & PTE_U ? 'u' : 's', entry & PTE_R ? 'r' : '-',
                    entry & PTE_W ? 'w' : '-', entry & PTE_X ? 'x' : '-');
        } 
        // 指向下一级页表 → 递归调用自己，继续遍历
        else if (level > 0) {
            print_pgdir_level((pde_t *)KADDR(PTE_ADDR(entry)), level - 1, va);
        }
    }
}

// sys_pgdir()：输出当前进程的实际映射及权限；框架没有 print_pgdir 的定义。
static int sys_pgdir(uint64_t arg[]) 
{
    cprintf("pgdir: pid=%d root=%016lx\n", current->pid, (unsigned long)current->pgdir);
    print_pgdir_level((pde_t *)KADDR(current->pgdir), 2, 0);
    return 0;
}

// 【T5 Challenge 1】sys_cowctl(cmd, addr, arg, flags)：观察 COW 页表状态、模拟 Dirty COW，见 libs/cowctl.h 与 kern/mm/cow.c
static int sys_cowctl(uint64_t arg[])
{
    return do_cowctl((int)arg[0], (uintptr_t)arg[1], (uintptr_t)arg[2], (uint32_t)arg[3]);
}


static int sys_gettime(uint64_t arg[]){
    return (int)ticks*10;
}
static int sys_lab6_set_priority(uint64_t arg[]){
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}
// 【lab6 T5 Challenge 1】sys_lab6_set_burst(burst)：声明当前进程（及之后 fork 的子进程）的预计运行时间，单位 tick
static int sys_lab6_set_burst(uint64_t arg[])
{
    lab6_set_burst((uint32_t)arg[0]);
    return 0;
}
// 【lab6 T5 Challenge 1】sys_lab6_set_delay(delay)：之后 fork 的子进程延迟 delay 个 tick 才到达
static int sys_lab6_set_delay(uint64_t arg[])
{
    lab6_set_delay((uint32_t)arg[0]);
    return 0;
}
// 【lab6 T5 Challenge 1】sys_lab6_sched_stat(pid, out)：查询调度统计（pid 为 0 查自己），结果写到用户缓冲区 out
static int sys_lab6_sched_stat(uint64_t arg[])
{
    struct sched_stat st;
    if (sched_stat_query((int)arg[0], &st) != 0)
    {
        return -E_INVAL;
    }
    if (!copy_to_user(current->mm, (void *)arg[1], &st, sizeof(st))) // 用户指针先检查可写再复制
    {
        return -E_INVAL;
    }
    return 0;
}static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority]  sys_lab6_set_priority,
    [SYS_lab6_set_delay]     sys_lab6_set_delay,
    [SYS_lab6_set_burst]     sys_lab6_set_burst,
    [SYS_lab6_sched_stat]    sys_lab6_sched_stat,
    [SYS_cowctl]            sys_cowctl,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

//lab5 function1 2411264
// syscall - 系统调用分发。调用号在 a0，参数在 a1~a5，返回值写回 a0。
// 分发表是按调用号下标初始化的稀疏数组（例如 SYS_putc = 30），没有用到的下标是 NULL，
// 所以调用号必须同时满足：不越界（0 <= num < NUM_SYSCALLS），且对应的表项非空；
// 否则是非法请求，返回 -E_INVAL，不能拿 NULL 当函数指针调用，也不能因为用户传错号就让内核 panic。
void syscall(void) 
{
    struct trapframe *tf = current->tf;
    uint64_t arg[5];
    int64_t num = (int64_t)tf->gpr.a0;
    if (num >= 0 && num < NUM_SYSCALLS && syscalls[num] != NULL) 
    {
        arg[0] = tf->gpr.a1;
        arg[1] = tf->gpr.a2;
        arg[2] = tf->gpr.a3;
        arg[3] = tf->gpr.a4;
        arg[4] = tf->gpr.a5;
        // 注意 sys_exec 成功时会把 tf 整个改写成用户程序的初始状态（a0 也被清零），
        // 这里再写入返回值 0，结果仍然正确
        tf->gpr.a0 = syscalls[num](arg);
        return;
    }
    cprintf("undefined syscall %ld, pid = %d, name = %s.\n", (long)num, current->pid, current->name);
    tf->gpr.a0 = -E_INVAL;
}
