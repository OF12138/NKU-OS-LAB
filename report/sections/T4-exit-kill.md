## 功能模块四：其余系统调用功能

**负责人：** 2414099-李云鹏（lyp）

### 模块功能描述

实现位置为 `kern/process/proc.c`：

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

本模块负责闭合进程的生命周期：`do_exit` 处理进程主动退出，`do_kill` 向目标进程发送退出请求，`do_yield` 主动让出 CPU。三者与功能模块二的 `do_wait` 配合，保证退出码可被父进程获取、资源分阶段安全释放、孤儿进程最终由 `initproc` 回收。

#### do_exit 的释放顺序

 `idleproc` 是无可运行进程时的调度保底，`initproc` 是孤儿进程的最终回收者，二者退出均直接 `panic`。对于普通用户进程，当 `mm != NULL` 时，先调用 `lsatp(boot_pgdir_pa)` 与 `flush_tlb()` 切回内核页表，避免在释放过程中继续使用即将销毁的地址空间；随后通过 `mm_count_dec(mm)` 递减共享计数，仅当计数归零（即最后一个使用者退出）时才依次执行 `exit_mmap`、`put_pgdir`、`mm_destroy`，最后将 `current->mm` 清空并将 `current->pgdir` 恢复为内核页表。内核线程的 `mm` 为 `NULL`，直接跳过上述步骤。

完成地址空间释放后，进入关中断临界区，将进程状态设为 `PROC_ZOMBIE`，记录 `exit_code` 并置位 `PF_EXITING`。若父进程正处于 `wait_state == WT_CHILD` 的等待状态，则将其唤醒；接着遍历 `current->cptr` 链表，将所有子进程逐一过继给 `initproc`。每摘下表头（最年轻的子进程）后，先清空剩余子链新表头的 `yptr`，再以头插法挂入 `initproc->cptr`，同步更新 `parent`、`yptr`、`optr` 及原表头的 `yptr`。若被过继的子进程本身已是僵尸态且 `initproc` 正在等待子进程，则同样唤醒 `initproc`。过继操作不增减进程数量，因此不修改全局进程链表、哈希表和 `nr_process`。最后恢复中断并调用 `schedule()` 切走；僵尸进程不会再被调度，若意外返回则 `panic`。

#### **为什么保留僵尸状态**

 `do_exit` 执行期间仍在使用当前进程自己的内核栈，因此不能自行释放内核栈与 PCB。父进程在 `do_wait` 中找到处于 `PROC_ZOMBIE` 的子进程后，读取其 `exit_code`，再从哈希表与父子链中摘除、递减 `nr_process`，最终释放内核栈和 PCB。僵尸态是父子进程交接退出信息与收尾资源的必要过渡阶段，而非资源泄漏。

#### do_yield 的调度时机

 do_yield 仅将 current->need_resched 置为 1 并返回 0，保持进程状态为 PROC_RUNNABLE。实际调度发生在 trap 返回用户态之前的检查点，与时钟中断触发的抢占共用同一入口。当系统中只有一个可运行用户进程时，调度器也可能再次选中该进程本身。

#### do_kill 的延迟退出

 do_kill 在关中断临界区内查找目标进程并检查状态：若目标不存在或为 idleproc/initproc，返回 -E_INVAL；若目标已带有 PF_EXITING 标志，返回 -E_KILLED；否则置位 PF_EXITING，并在目标 wait_state 包含 WT_INTERRUPTED 时将其唤醒，返回 0。do_kill 不在调用者上下文中直接销毁目标进程的资源，而是由目标进程自行延迟退出：可运行目标会在下一次 trap 返回用户态前检测到 PF_EXITING 并执行 do_exit(-E_KILLED)；在 do_wait 中睡眠的目标被唤醒后，同样在 do_wait 内部检查该标志并退出。进程“自杀”也经由 trap 返回前的退出检查处理，不会再回到用户态继续执行。

| 与功能模块二（`do_wait`）的约定 | 本模块行为 | `do_wait` 对应行为 |
|---|---|---|
| `WT_CHILD` 包含 `WT_INTERRUPTED` | 子进程退出唤醒父进程；`do_kill` 可打断该等待 | 睡眠时置 `WT_CHILD`，醒来后检查 `PF_EXITING` |
| `PROC_ZOMBIE` 与 `exit_code` | 先释放用户地址空间，再公布僵尸态与退出码 | 仅回收处于僵尸态的子进程，并写回退出码 |
| `cptr` 指向最年轻孩子，`optr` 指向更老兄弟 | 过继后保持双向兄弟链与 `parent` 指针一致 | 沿 `optr` 遍历子进程，通过 `remove_links` 摘链 |
| 全局进程链与 `nr_process` | 退出阶段保留原状，不自行递减计数 | 回收阶段负责摘链并递减 `nr_process` |

### 最终提示词

以下按最终实现的功能整理为可复用的四段式提示词：

````markdown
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

````

### 实现迭代过程

1. **核心逻辑核查。** 对 `do_exit`、`do_yield`、`do_kill` 的主体实现进行逐项核查，确认 `mm` 引用计数、父进程唤醒、孤儿进程头插过继、自杀路径以及与 `do_wait` 的回收职责划分均符合预期，完整评测 `make grade` 达到 130/130。
2. **补全过继过程的链表不变量。** 自查发现 `do_exit` 在过继子进程时，从 `current->cptr` 摘下链表头后没有立即清空剩余子链新表头的 `yptr`。虽然关中断循环结束时所有子节点都会被移交、常规测例下未暴露故障，但中间迭代步骤中存在指向已摘除节点的悬空指针。据此在摘除表头后立即置新头 `yptr = NULL`，确保每一步的剩余子链均保持有效，同时清理了仍将函数描述为 `panic` 占位的过时注释。
3. **单测运行方式调整。** 单独运行用户测例时，框架原有的 `run-nox` 目标因空磁盘参数（`-drive file=,media=disk,cache=writeback`）报错无法启动；改用 `make build-<prog>` 编译指定用户程序后再运行 `make qemu`，在不修改 `Makefile` 与评测脚本的前提下完成了各用例的独立验证。

### 测试与验证

在 WSL Ubuntu-22.04（SiFive GCC 10.2.0、QEMU 4.1.1 / OpenSBI v0.4）环境下验证：`make` 零警告、零错误，`make grade` 总分 130/130。关键用例覆盖情况如下：`exit` 验证退出码传递与重复 `wait` 失败；`yield` 验证主动让出 CPU；`spin` 验证时钟抢占以及 `kill returns 0`、`wait returns 0`；`forktest` 验证批量子进程的退出与回收。

复现命令：配置 QEMU 4.1.1 后执行 `make`、`make qemu` 与 `make grade`。

**运行末尾与验证边界。** 执行普通 `make qemu` 时，系统会在打印 `all user-mode processes have quit.` 和 `init check memory pass.` 之后触发 `initproc exit.` 的保护性 `panic`：这是因为 `init_main` 正常返回后，内核线程退出入口调用了 `do_exit`，而 `initproc` 按设计不允许退出，属于预期收尾行为而非用户测例中途失败。此外，`init_main` 中的检查能断言父子链清空、`nr_process == 2` 且全局进程链仅剩 `initproc`；但由于框架中 `kallocated()` 恒为 0，且物理空闲页相等断言已因 SLOB 分配器缓存原因在功能模块二中取消，因此 `init check memory pass.` 本身不能单独证明零内存泄漏，内存安全仍需依靠正确的 `mm` 引用计数与分阶段回收顺序来保证。
