# T1 用户态系统调用：最终提示词

本文件依据框架接口和最终实现整理功能规格，不记录会话原文。

[PROMPT]

在 `code/kern/trap/trap.c` 和 `code/kern/syscall/syscall.c` 中实现用户态系统调用链。直接修改真实文件，保留其他模块实现、学习注释与 `lab` 标记。完成 `ecall` 分发、九个 `sys_*` 包装函数、非法调用号处理与真实页表查看功能；用户地址校验沿用 `do_wait`/`do_execve` 的语义层检查。已有实现保留原作者标记，新增实现标记 `2414099`。不得修改课程评测脚本。输出函数流程、边界处理与实际编译运行结果。

[RELY]

以下代码来自框架导入提交 `6377fe4`，省略注释。

`code/libs/unistd.h`：
```c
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
```

`code/kern/process/proc.h`：
```c
extern struct proc_struct *idleproc, *initproc, *current;
struct proc_struct *find_proc(int pid);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_exit(int error_code);
int do_yield(void);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_kill(int pid);
```

`code/kern/trap/trap.h`：
```c
struct trapframe
{
    struct pushregs gpr;
    uintptr_t status;
    uintptr_t epc;
    uintptr_t tval;
    uintptr_t cause;
};
```

`code/kern/mm/vmm.h`：
```c
bool user_mem_check(struct mm_struct *mm, uintptr_t start, size_t len, bool write);
```

`code/kern/mm/mmu.h`（页表遍历使用既有宏）：
```c
#define PTE_ADDR(pte) (((uintptr_t)(pte) & ~0x3FF) << (PTXSHIFT - PTE_PPN_SHIFT))
#define NPDEENTRY 512 // page directory entries per page directory
#define PGSHIFT 12                  // log2(PGSIZE)
#define PTE_V 0x001    // Valid
#define PTE_R 0x002    // Read
#define PTE_W 0x004    // Write
#define PTE_X 0x008    // Execute
#define PTE_U 0x010    // User
```

框架 `pmm.h` 提供 `KADDR(pa)`；`stdio.h` 提供 `cprintf`、`cputchar`。这些接口用于只读访问内核维护的页表和输出结果，不引用本模块新实现作为先决条件。

[GUARANTEE]

```c
void exception_handler(struct trapframe *tf);
void syscall(void);
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

[SPECIFICATION]

1. `exception_handler`
   - Pre-Condition：`trap` 已将本次 `tf` 安装到 `current->tf`，且 `cause` 为 `CAUSE_USER_ECALL`。
   - Post-Condition：先执行 `epc += 4`，再调用 `syscall()`；不读取 `epc` 指向的指令内存。
   - Case：`sys_exec` 可能重建 `tf`，不能在 `syscall()` 返回后再递增新入口；保留其他异常与 `kernel_execve` 的既有路径。
2. `syscall`
   - Pre-Condition：`a0` 为调用号，`a1`～`a5` 为至多五个参数。
   - Post-Condition：合法且非空的表项仅执行一次，返回值写回 `tf->gpr.a0`。
   - Case：负数、`0`、稀疏表空项及越界编号均返回 `-E_INVAL`，不 `panic`、不越界调用。
3. `sys_exit`
   - Pre-Condition：`arg[0]` 为退出码。
   - Post-Condition：转交 `do_exit((int)arg[0])`，成功退出不返回。
4. `sys_fork`
   - Pre-Condition：`current->tf` 保存用户栈指针 `sp` 和返回现场。
   - Post-Condition：调用 `do_fork(0, current->tf->gpr.sp, current->tf)`，由复制模块建立子进程返回值 `0`。
5. `sys_wait`
   - Pre-Condition：`arg[0]` 为目标 `pid`，`arg[1]` 为可空的退出码指针。
   - Post-Condition：交给 `do_wait`；非空指针由其通过 `user_mem_check` 检查可写性。
6. `sys_exec`
   - Pre-Condition：四个参数依次为 `name`、`len`、`binary`、`size`；`binary` 使用框架约定的内嵌 ELF 映像。
   - Post-Condition：按正确类型调用 `do_execve`，装载成功后保留其重建的 `tf`；`name` 的可读性由 `do_execve` 检查。
   - Requirements：当前接口仅面向内核内嵌 ELF 映像，任意不可信 ELF 的完整边界检查属于装载模块的后续审查范围。
7. `sys_yield`
   - Pre-Condition：存在 `current`。
   - Post-Condition：返回 `do_yield()` 的结果，由 `trap` 返回用户态前处理调度请求。
8. `sys_kill`
   - Pre-Condition：`arg[0]` 为目标 `pid`。
   - Post-Condition：返回 `do_kill((int)arg[0])` 的结果。
9. `sys_getpid`
   - Pre-Condition：存在 `current`。
   - Post-Condition：返回 `current->pid`。
10. `sys_putc`
    - Pre-Condition：`arg[0]` 为字符值。
    - Post-Condition：通过 `cputchar` 输出字符，返回 `0`。
11. `sys_pgdir`
    - Pre-Condition：`current->pgdir` 为有效的 Sv39 根页表物理地址。
    - Post-Condition：只读输出实际叶子映射的 VA、PA、大小与 U/R/W/X 权限，返回 `0`。
    - Case：跳过无效项；`R`/`W`/`X` 非零即视为叶子（含大页）；仅非叶子且 `level > 0` 时递归；VA 按 bit 38 符号扩展；不修改页表或分配物理页。

验证：`make`、`make qemu`、`make grade`；额外检查负数、空项、边界调用号及 `pgdir` 的实际页表输出，不以 `pgdir pass` 字样代替页表内容核对。
