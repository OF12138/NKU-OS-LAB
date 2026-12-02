# T4 进程退出、让出 CPU 与终止：最终提示词

本文件依据实际实现整理功能规格，不记录会话原文。

[PROMPT]

在 `code/kern/process/proc.c` 中实现 `do_exit`、`do_yield`、`do_kill`，并与现有 `do_wait`、调度器及 `trap` 返回路径正确衔接。直接修改真实文件，保留其他模块实现与课程评测脚本，保留 `lab5 function4` 标记并署名 `2414099`。输出资源释放顺序、父子链不变量、错误码设计与实际验证结果。

[RELY]

以下来自框架导入提交 `6377fe4`，省略注释。`code/kern/process/proc.h`：
```c
struct proc_struct
{
    enum proc_state state;
    int pid;
    int runs;
    uintptr_t kstack;
    volatile bool need_resched;
    struct proc_struct *parent;
    struct mm_struct *mm;
    struct context context;
    struct trapframe *tf;
    uintptr_t pgdir;
    uint32_t flags;
    char name[PROC_NAME_LEN + 1];
    list_entry_t list_link;
    list_entry_t hash_link;
    int exit_code;
    uint32_t wait_state;
    struct proc_struct *cptr, *yptr, *optr;
};

#define PF_EXITING 0x00000001

#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000

extern struct proc_struct *idleproc, *initproc, *current;
struct proc_struct *find_proc(int pid);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_exit(int error_code);
int do_yield(void);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_kill(int pid);
```

`code/kern/mm/vmm.h`：
```c
void mm_destroy(struct mm_struct *mm);
void exit_mmap(struct mm_struct *mm);
static inline int
mm_count_dec(struct mm_struct *mm)
{
    mm->mm_count -= 1;
    return mm->mm_count;
}
```

`code/kern/mm/pmm.h`：
```c
extern uintptr_t boot_pgdir_pa;
```

框架已有 `static put_pgdir`、`lsatp`、`flush_tlb`、`local_intr_save`/`local_intr_restore`、`wakeup_proc`、`schedule`。集成约定：`do_wait` 以 `WT_CHILD` 睡眠，唤醒后检查 `PF_EXITING`，仅回收僵尸进程的内核栈与 PCB，并摘除哈希表与父子链；`trap` 返回用户态前检查 `PF_EXITING` 与 `need_resched`。

[GUARANTEE]

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

[SPECIFICATION]

1. `do_exit`
   - Pre-Condition：`current` 与其父进程均有效；可能持有 `mm` 及若干子进程。
   - Post-Condition：`idleproc` 或 `initproc` 调用则 `panic`；其余进程若 `mm != NULL`，先切回 `boot_pgdir_pa` 并刷新 TLB，`mm_count_dec` 归零后依次执行 `exit_mmap`、`put_pgdir`、`mm_destroy`，再清空 `mm` 并恢复 `pgdir`。随后在关中断临界区内设置 `PROC_ZOMBIE`、`exit_code`、`PF_EXITING`，按需唤醒等待子进程的父进程，将所有子进程过继给 `initproc` 并维护 `parent`/`cptr`/`optr`/`yptr`；若过继对象已是僵尸且 `initproc` 正在等待，则唤醒 `initproc`。恢复中断后调用 `schedule()`，不允许正常返回。
   - Case：`mm == NULL` 跳过地址空间释放；共享 `mm` 不提前释放；子进程数量为 0、1 或多个；父进程已等待或尚未等待；过继对象正在运行或已处于僵尸态。
   - Requirements：不得释放自身仍在使用的内核栈和 PCB；不得提前从全局进程链或哈希表中删除自身；每次摘下子链表头后立即置新头 `yptr = NULL`，不修改 `nr_process`。
2. `do_yield`
   - Pre-Condition：`current` 有效。
   - Post-Condition：设置 `current->need_resched = 1` 并返回 `0`；保持 `PROC_RUNNABLE`，实际调度由返回用户态前的 `trap` 完成。
3. `do_kill`
   - Pre-Condition：`pid` 为任意整数。
   - Post-Condition：查找、状态检查、置标志与按需唤醒均在关中断临界区内完成。目标不存在或为 `idleproc`/`initproc` 时返回 `-E_INVAL`；已有 `PF_EXITING` 时返回 `-E_KILLED`；否则置 `PF_EXITING`，仅当 `wait_state & WT_INTERRUPTED` 时唤醒目标，返回 `0`。
   - Case：可运行目标在下一次 `trap` 返回前退出；`WT_CHILD` 睡眠目标被唤醒后由 `do_wait` 退出；不可中断睡眠仅置标志；进程自杀不返回用户态；重复 `kill` 不再次唤醒；不直接销毁目标的 `mm`、内核栈或 PCB。

验证：在统一 QEMU 4.1.1 环境下运行 `make`、`make qemu`、`make grade`，检查 `exit`、`spin`、`yield`、`forktest`，并说明内存检查的实际覆盖范围。
