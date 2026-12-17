#include <defs.h>
#include <unistd.h>
#include <stdarg.h>
#include <syscall.h>

#define MAX_ARGS            5

static inline int syscall(int64_t num, ...)
{
    // 把传入的可变参数统一放入数组 a 中，方便后面的汇编代码使用。
    va_list ap;
    va_start(ap, num);
    uint64_t a[MAX_ARGS];
    int i, ret;
    for (i = 0; i < MAX_ARGS; i ++)   a[i] = va_arg(ap, uint64_t);
    va_end(ap);

    // 将参数放入 CPU 寄存器，a0 <- num，其余为可变参数
    // 内联汇编：参数装进 a0~a5，执行 ecall（用户态到此为止）
    //调用约定： 调用号放在 a0，参数放在 a1~a5（不同于 Linux 把调用号放 a7）。
    //返回值： sd a0, %0 把返回值存到变量 ret。内核会把结果写进 trapframe 的 a0，sret 回来后寄存器里就是结果。
    // ecall 是CPU硬件实现的.
    asm volatile (
        "lw a0, %1\n"
        "lw a1, %2\n"
        "lw a2, %3\n"
        "lw a3, %4\n"
        "lw a4, %5\n"
        "lw a5, %6\n"
        "ecall\n"
        "sw a0, %0"
        : "=m" (ret)
        : "m" (num),
          "m" (a[0]),
          "m" (a[1]),
          "m" (a[2]),
          "m" (a[3]),
          "m" (a[4])
        : "memory"
      );
    return ret;
}

int sys_exit(int64_t error_code) {return syscall(SYS_exit, error_code);}   // 退出当前进程
int sys_fork(void) {return syscall(SYS_fork);}                              // 创建子进程
int sys_wait(int64_t pid, int *store) {return syscall(SYS_wait, pid, store);} // 等待子进程退出
int sys_yield(void) {return syscall(SYS_yield);}                            // 主动让出 CPU
int sys_kill(int64_t pid) {return syscall(SYS_kill, pid);}                  // 请求终止指定进程
int sys_getpid(void) {return syscall(SYS_getpid);}                          // 获取当前进程 PID
int sys_putc(int64_t c) {return syscall(SYS_putc, c);}                      // 输出字符
int sys_pgdir(void) {return syscall(SYS_pgdir);}                            // 查看页表
int sys_cowctl(int64_t cmd, uintptr_t addr, uintptr_t arg, uint32_t flags) {return syscall(SYS_cowctl, cmd, addr, arg, flags);} // 【T5】COW 观察 / Dirty COW 模拟

int
sys_gettime(void) {
    return syscall(SYS_gettime);
}

void
sys_lab6_set_priority(uint64_t priority)
{
    syscall(SYS_lab6_set_priority, priority);
}

// 【lab6 T5 Challenge 1】
int
sys_lab6_set_burst(uint64_t burst) {
    return syscall(SYS_lab6_set_burst, burst);
}

int
sys_lab6_sched_stat(int64_t pid, uintptr_t out) {
    return syscall(SYS_lab6_sched_stat, pid, out);
}

int
sys_lab6_set_delay(uint64_t delay) {
    return syscall(SYS_lab6_set_delay, delay);
}
