#include <ulib.h>
#include <stdio.h>
#include <schedstat.h>

/*
【lab6 T5 Challenge 1 2411264】调度算法对比测试。
父进程 fork NJOB 个 CPU 密集型作业。fork 前父进程用三个系统调用为下一个子进程设定参数（子进程继承）：
  lab6_set_burst(运行时间)  SJF/SRTF 据此排序；
  lab6_setpriority(优先级)  PRIO、Stride、CFS 使用；
  lab6_set_delay(到达延迟)  子进程先在内核中睡眠这么多 tick 再变为可运行，用来构造先后到达的负载
                            （不靠子进程自己 sleep：非抢占的 FIFO/SJF 下它可能根本轮不到 CPU 去调用 sleep）。
每个作业一直计算，直到内核统计的 CPU 时间达到声明的运行时间，然后退出。全部结束后父进程取回各作业的统计：
  周转时间 = finish - arrive；等待时间 = 周转时间 - cpu；响应时间 = first - arrive；runs = 被调度的次数。
同一个程序在 make SCHED=<算法> 下各运行一次，就能在相同负载下比较各算法的指标。时间单位：tick（10 ms）。

场景 1（同时到达）：5 个作业在 0 时刻一起到达，最长的 A 排在最前（FIFO 的“护航效应”）。
场景 2（先后到达）：A 先到并开始运行，较短的作业在它运行期间陆续到达（考察抢占式算法能否及时照顾后到的短作业）。
*/

#define NJOB 5
static const char name[NJOB] = {'A', 'B', 'C', 'D', 'E'};
static const int burst[NJOB] = {40, 8, 24, 4, 16};
static const int prio[NJOB] = {3, 1, 5, 2, 4};
static const int delay_same[NJOB] = {0, 0, 0, 0, 0};
static const int delay_staggered[NJOB] = {0, 6, 10, 14, 20};

static void
spin_delay(void)
{
    volatile int j = 0;
    for (int i = 0; i < 200; i++)
    {
        j = !j;
    }
}

// 计算直到自己用掉 need 个 tick 的 CPU 时间（以内核统计为准，不受被抢占、等待的影响）
static void
work(int need)
{
    struct sched_stat st;
    while (1)
    {
        for (int k = 0; k < 2000; k++)
        {
            spin_delay();
        }
        lab6_sched_stat(0, &st);
        if ((int)st.cpu >= need)
        {
            return;
        }
    }
}

static void
run_scenario(const char *title, const int *delay)
{
    int pids[NJOB];
    cprintf("schedbench: %s\n", title);
    for (int i = 0; i < NJOB; i++)
    {
        lab6_set_burst(burst[i]);
        lab6_setpriority(prio[i]);
        lab6_set_delay(delay[i]);
        if ((pids[i] = fork()) == 0)
        {
            work(burst[i]);
            exit(0);
        }
        if (pids[i] < 0)
        {
            panic("schedbench: fork failed\n");
        }
    }
    lab6_set_burst(0); // 恢复父进程自己的参数
    lab6_set_delay(0);

    for (int i = 0; i < NJOB; i++)
    {
        int code;
        waitpid(pids[i], &code);
    }

    int sum_turn = 0, sum_wait = 0, sum_resp = 0, sum_runs = 0;
    cprintf("job pid burst prio arrive first finish  cpu turnaround waiting response runs\n");
    for (int i = 0; i < NJOB; i++)
    {
        struct sched_stat st;
        if (lab6_sched_stat(pids[i], &st) != 0)
        {
            panic("schedbench: no stat for pid %d\n", pids[i]);
        }
        int turn = st.finish - st.arrive;
        int wait = turn - st.cpu;
        int resp = st.first - st.arrive;
        sum_turn += turn;
        sum_wait += wait;
        sum_resp += resp;
        sum_runs += st.runs;
        cprintf("  %c %3d %5d %4d %6d %5d %6d %4d %10d %7d %8d %4d\n", name[i], st.pid, st.burst, st.priority,
                st.arrive, st.first, st.finish, st.cpu, turn, wait, resp, st.runs);
    }
    // 平均值保留一位小数（整数运算：乘 10 再除）
    cprintf("avg turnaround %d.%d  avg waiting %d.%d  avg response %d.%d  total runs %d\n",
            sum_turn * 10 / NJOB / 10, sum_turn * 10 / NJOB % 10, sum_wait * 10 / NJOB / 10, sum_wait * 10 / NJOB % 10,
            sum_resp * 10 / NJOB / 10, sum_resp * 10 / NJOB % 10, sum_runs);
}

int
main(void)
{
    cprintf("schedbench: %d jobs, burst(ticks) =", NJOB);
    for (int i = 0; i < NJOB; i++)
    {
        cprintf(" %c:%d", name[i], burst[i]);
    }
    cprintf("\n");
    run_scenario("scenario 1: all jobs arrive at once", delay_same);
    run_scenario("scenario 2: staggered arrivals (A:+0 B:+6 C:+10 D:+14 E:+20)", delay_staggered);
    cprintf("schedbench pass.\n");
    return 0;
}
