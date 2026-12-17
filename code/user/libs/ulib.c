#include <defs.h>
#include <syscall.h>
#include <stdio.h>
#include <ulib.h>

/*
这些用户程序依赖的系统调用接口都封装在 user/libs/ulib.c 里。
它们的设计方式很朴素：
用户代码调用的是普通 C 函数，底层真正做事的是 sys_* 系统调用封装。
所以库函数本身不特权，
它只负责把请求按约定格式交给内核。真正的特权工作在 ecall 之后由内核完成。
*/

void exit(int error_code) 
{
    sys_exit(error_code);
    // 执行完 sys_exit 后，按理说进程就结束了，后面的语句不应该再执行，
    // 所以执行到这里就说明 exit 失败了。
    cprintf("BUG: exit failed.\n");
    while (1);
}
int fork(void) { return sys_fork();}
int wait(void) {return sys_wait(0, NULL);}
int waitpid(int pid, int *store) {return sys_wait(pid, store);}
void yield(void) { sys_yield();}
int kill(int pid) { return sys_kill(pid);}
int getpid(void) {return sys_getpid();}
//print_pgdir - print the PDT&PT
void print_pgdir(void) {  sys_pgdir();}

// 【T5 Challenge 1】COW 观察与 Dirty COW 模拟，cmd 和 flags 见 libs/cowctl.h
int cowctl(int cmd, const void *addr, uintptr_t arg, uint32_t flags) { return sys_cowctl(cmd, (uintptr_t)addr, arg, flags); }

// ![image](../../../.vscode/image-comment/Screenshot-2026-12-02-140634.png)

/*

*/
unsigned int
gettime_msec(void) {
    return (unsigned int)sys_gettime();
}

void
lab6_setpriority(uint32_t priority)
{
    sys_lab6_set_priority(priority);
}

// 【lab6 T5 Challenge 1】
void
lab6_set_burst(uint32_t burst) {
    sys_lab6_set_burst(burst);
}

int
lab6_sched_stat(int pid, struct sched_stat *st) {
    return sys_lab6_sched_stat(pid, (uintptr_t)st);
}

void
lab6_set_delay(uint32_t delay) {
    sys_lab6_set_delay(delay);
}
