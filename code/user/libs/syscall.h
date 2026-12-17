#ifndef __USER_LIBS_SYSCALL_H__
#define __USER_LIBS_SYSCALL_H__

int sys_exit(int64_t error_code);
int sys_fork(void);
int sys_wait(int64_t pid, int *store);
int sys_yield(void);
int sys_kill(int64_t pid);
int sys_getpid(void);
int sys_putc(int64_t c);
int sys_pgdir(void);
int sys_gettime(void);
/* For lab6 only */
void sys_lab6_set_priority(uint64_t priority);
int sys_cowctl(int64_t cmd, uintptr_t addr, uintptr_t arg, uint32_t flags);
/* 【lab6 T5 Challenge 1】 */
int sys_lab6_set_burst(uint64_t burst);
int sys_lab6_set_delay(uint64_t delay);
int sys_lab6_sched_stat(int64_t pid, uintptr_t out);

#endif /* !__USER_LIBS_SYSCALL_H__ */
