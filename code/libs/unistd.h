#ifndef __LIBS_UNISTD_H__
#define __LIBS_UNISTD_H__

#define T_SYSCALL 0x80

/*
系统调用是用户态程序获得内核服务的标准入口。
用户程序并不直接操作内核数据结构，而是先把系统调用号和参数放入约定位置，
再通过 ecall 进入异常处理流程，由内核根据当前进程的 trapframe 完成分发
*/


/* syscall number */
#define SYS_exit            1
#define SYS_fork            2
#define SYS_wait            3
#define SYS_exec            4
#define SYS_clone           5
#define SYS_yield           10
#define SYS_sleep           11
#define SYS_kill            12
#define SYS_gettime         17
#define SYS_getpid          18
#define SYS_brk             19
#define SYS_mmap            20
#define SYS_munmap          21
#define SYS_shmem           22
#define SYS_putc            30
#define SYS_pgdir           31
#define SYS_cowctl          32  // 【T5 Challenge 1】COW 观察与 Dirty COW 模拟，见 libs/cowctl.h
/*only for lab6*/
#define SYS_lab6_set_priority 255

/* SYS_fork flags */
#define CLONE_VM 0x00000100     // set if VM shared between processes
#define CLONE_THREAD 0x00000200 // thread group

#endif /* !__LIBS_UNISTD_H__ */
