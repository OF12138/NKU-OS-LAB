#ifndef __USER_LIBS_ULIB_H__
#define __USER_LIBS_ULIB_H__

#include <defs.h>

void __warn(const char *file, int line, const char *fmt, ...);
void __noreturn __panic(const char *file, int line, const char *fmt, ...);

#define warn(...)                                       \
    __warn(__FILE__, __LINE__, __VA_ARGS__)

#define panic(...)                                      \
    __panic(__FILE__, __LINE__, __VA_ARGS__)

#define assert(x)                                       \
    do {                                                \
        if (!(x)) {                                     \
            panic("assertion failed: %s", #x);          \
        }                                               \
    } while (0)

// static_assert(x) will generate a compile-time error if 'x' is false.
#define static_assert(x)                                \
    switch (x) { case 0: case (x): ; }

void __noreturn exit(int error_code);
int fork(void);
int wait(void);
int waitpid(int pid, int *store);
void yield(void);
int kill(int pid);
int getpid(void);
void print_pgdir(void);
unsigned int gettime_msec(void);
void lab6_setpriority(uint32_t priority);
int cowctl(int cmd, const void *addr, uintptr_t arg, uint32_t flags); // 【T5】见 libs/cowctl.h
// 【lab6 T5 Challenge 1】调度统计，见 libs/schedstat.h
struct sched_stat;
void lab6_set_delay(uint32_t delay);                  // 之后 fork 的子进程延迟 delay 个 tick 才到达
void lab6_set_burst(uint32_t burst);                  // 声明预计运行时间（tick），之后 fork 的子进程继承
int lab6_sched_stat(int pid, struct sched_stat *st);   // 查询统计：pid 为 0 查自己，否则查已退出的子进程

#endif /* !__USER_LIBS_ULIB_H__ */

