# Lab 5 提示词汇总

各任务按指导书的四段式模板整理的最终版提示词。


---

<!-- prompt:T1-syscall.prompt.md -->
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


---

<!-- prompt:T2-first-user.prompt.md -->
# T2 创建加载第一个用户进程：最终提示词

## 创建、装载并回收第一个用户进程（alloc_proc / kernel_thread / init_main / user_main / kernel_execve / do_execve / load_icode / do_wait）

[PROMPT]

任务：在 lab5 的 `code/kern/process/proc.c` 中更新和实现功能模块二的函数，让 `initproc`（pid 1）创建内核线程 `user_main`（pid 2），由它通过 `kernel_execve` 把自己替换成链接在内核镜像里的用户程序并进入 U 态运行；`initproc` 循环 `do_wait` 回收全部子进程后检查进程关系已经恢复。另外在 `code/kern/trap/trapentry.S` 末尾新增汇编函数 `kernel_execve_ret`。代码放在对应的 `lab5 function2 YOUR CODE` 标记处（`YOUR CODE` 换成学号 2411264）：要更新的 lab4 函数（`alloc_proc`、`kernel_thread`）整体放到其 `update` 标记之后，lab5 新增的部分用 `【lab5】` 注释标出。直接修改真实文件，保留现有代码、标记和学习注释；不修改 `tools/` 下的评测文件和 `do_wait`、`do_execve` 等函数名。`do_exit`、`do_yield`、`do_kill` 属于功能模块四，不要实现。每个函数前写中文注释说明处理流程。输出：修改内容、每个函数的流程说明和实际验证结果。

[RELY]

以下摘自框架导入提交 `6377fe4`，省略注释。

`code/kern/process/proc.h`（lab5 在 lab4 的基础上新增了后三个字段和相关宏）：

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

int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_exit(int error_code);
```

`code/kern/process/proc.c` 中已有的函数与宏（lab4 的 `alloc_proc`、`kernel_thread`、`do_fork`、`proc_init` 已由 T0 填回，`do_fork` 由功能模块三改用 `set_links`）：

```c
static int nr_process = 0;

static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)
```

另有 `find_proc(pid)`、`put_kstack(proc)`、`set_proc_name(proc, name)`、`schedule()`、`wakeup_proc(proc)`，以及 `local_intr_save(flag)` / `local_intr_restore(flag)`（`sync.h`）。`make build-<程序名>` 会以 `-DTEST=<程序名> -DTESTSTART=..._out_start -DTESTSIZE=..._out_size` 重新编译内核。

`code/kern/mm/vmm.h`（`mm_struct` 的 `pgdir` 是页目录的内核虚拟地址）：

```c
#define VM_READ 0x00000001
#define VM_WRITE 0x00000002
#define VM_EXEC 0x00000004
#define VM_STACK 0x00000008

struct mm_struct *mm_create(void);
void mm_destroy(struct mm_struct *mm);
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store);
void exit_mmap(struct mm_struct *mm);
bool user_mem_check(struct mm_struct *mm, uintptr_t start, size_t len, bool write);
```

另有内联函数 `mm_count_inc(mm)`、`mm_count_dec(mm)`（共享计数加 1 / 减 1，返回新值）。

`code/kern/mm/pmm.h`、`memlayout.h`、`mmu.h`、`libs/riscv.h`：

```c
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store);
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm);
size_t nr_free_pages(void);
extern uintptr_t boot_pgdir_pa;

#define USERTOP 0x80000000
#define USTACKTOP USERTOP
#define USTACKPAGE 256
#define USTACKSIZE (USTACKPAGE * PGSIZE)
#define KSTACKSIZE (KSTACKPAGE * PGSIZE)

#define PTE_V 0x001
#define PTE_R 0x002
#define PTE_W 0x004
#define PTE_X 0x008
#define PTE_U 0x010

#define SSTATUS_SIE 0x00000002
#define SSTATUS_SPIE 0x00000020
#define SSTATUS_SPP 0x00000100

static inline void
lsatp(unsigned long pgdir)
{
  write_csr(satp, 0x8000000000000000 | (pgdir >> RISCV_PGSHIFT));
}
```

另有内联函数 `page2kva(page)`（物理页的内核虚拟地址）、`flush_tlb()`（`sfence.vma`）和宏 `PADDR(kva)`。`size_t kallocated(void)`（`kmalloc.h`，本框架恒返回 0）。kmalloc 使用 SLOB：小对象不够时整页扩充，`kfree` 后不把页还给物理内存管理器。

`code/libs/elf.h`：

```c
#define ELF_MAGIC 0x464C457FU
#define ELF_PT_LOAD 1
#define ELF_PF_X 1
#define ELF_PF_W 2
#define ELF_PF_R 4

struct elfhdr {
    uint32_t e_magic;
    uint8_t e_elf[12];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
};

struct proghdr {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_va;
    uint64_t p_pa;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
};
```

`code/kern/trap/trap.h` 与 `trapentry.S`（T0 已把 `RESTORE_ALL` 扩充为：`SPP == 0` 时把 `sp + 36*REGBYTES` 写入 `sscratch`）：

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

```asm
    .globl __trapret
__trapret:
    RESTORE_ALL
    sret
```

trapframe 共 36 个 `REGBYTES` 字（32 个通用寄存器 + status、epc、tval、cause）。

与功能模块一的接口约定：`exception_handler` 遇到 `CAUSE_BREAKPOINT`、`trap_in_kernel(tf)` 且 `tf->gpr.a7 == 10` 时，执行 `tf->epc += 4; syscall(); kernel_execve_ret(tf, current->kstack + KSTACKSIZE);`；`syscall()` 从 `current->tf` 的 a0 取调用号（`SYS_exec = 4`）、a1~a5 取参数，`sys_exec` 调用 `do_execve(name, len, binary, size)`。

评测（`tools/test_lab5.c`、`tools/grade.sh`）：`test_lab5_process_create` 在 `proc_init` 末尾检查 `initproc->parent == idleproc`；`test_lab5_process_control` 在 `init_main` 开头检查 `do_wait(-1, NULL) == -E_BAD_PROC`；各用户程序的输出须包含 `kernel_execve: pid = 2, name = "<程序名>".`、`all user-mode processes have quit.`、`init check memory pass.`。

[GUARANTEE]

```c
static struct proc_struct *alloc_proc(void);                                  // 更新
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);       // 更新
static int load_icode(unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
static int user_main(void *arg);
static int init_main(void *arg);                                              // 更新
```

```asm
# trapentry.S，a0 = tf，a1 = 本进程内核栈顶
    .globl kernel_execve_ret
kernel_execve_ret:
```

[SPECIFICATION]

**alloc_proc**
- Post-Condition：在 lab4 的初始化之外，`exit_code = 0`、`wait_state = 0`、`cptr = yptr = optr = NULL`。

**kernel_thread**
- Post-Condition：调用 `do_fork(clone_flags | CLONE_VM, 0, &tf)`，内核线程与父进程共享（为空的）mm，`copy_mm` 不做复制。

**load_icode**
- Pre-Condition：`current->mm == NULL`（否则 panic）；`current->tf` 指向本次 trap 的 trapframe。
- Post-Condition：成功时 `current->mm` 为新建的 mm（`mm_count == 1`），`current->pgdir == PADDR(mm->pgdir)`，satp 已切换到新页表；trapframe 被清零后设 `gpr.sp = USTACKTOP`、`epc = e_entry`、`status` 为原值清 `SPP`、清 `SIE`、置 `SPIE`。
- Case 1：`e_magic != ELF_MAGIC` 或某段 `p_filesz > p_memsz` → 返回 `-E_INVAL_ELF`。
- Case 2：只处理 `p_type == ELF_PT_LOAD` 的段。vma 权限由 `ELF_PF_R/W/X` 得到；PTE 权限为 `PTE_U | PTE_V` 加 R/W/X，可写时一并给 `PTE_R`（RISC-V 不允许只写不读）。
- Case 3：段覆盖的每一页：已映射（`get_page` 非空）就沿用，否则 `pgdir_alloc_page` 后整页清零；再把落在本页内的 `[p_va, p_va + p_filesz)` 部分从 `binary + p_offset` 复制进去。bss 由清零得到。
- Case 4：用户栈 vma 为 `[USTACKTOP - USTACKSIZE, USTACKTOP)`，`VM_READ | VM_WRITE | VM_STACK`，预先映射顶部 4 页（`PTE_U | PTE_V | PTE_R | PTE_W`）。
- Case 5：任何一步失败，按 `exit_mmap` → `put_pgdir` → `mm_destroy` 的逆序释放，返回 `-E_NO_MEM` 或 `-E_INVAL_ELF`。

**do_execve**
- Case 1：`!user_mem_check(current->mm, name, len, 0)` → 返回 `-E_INVAL`。
- Case 2：名字截断到 `PROC_NAME_LEN` 并先复制到局部数组（旧地址空间随后释放）。
- Case 3：`current->mm != NULL` 时先 `lsatp(boot_pgdir_pa)`，`mm_count_dec` 到 0 才 `exit_mmap`、`put_pgdir`、`mm_destroy`，然后 `current->mm = NULL`。
- Case 4：`load_icode` 失败 → `do_exit(ret)`；成功 → `set_proc_name`，返回 0。

**do_wait**
- Case 1：`code_store != NULL` 且 `!user_mem_check(current->mm, code_store, sizeof(int), 1)` → 返回 `-E_INVAL`。
- Case 2：`pid != 0` 时只看 `find_proc(pid)` 且其 `parent == current`；`pid == 0` 时沿 `current->cptr`、`optr` 遍历所有子进程。
- Case 3：找到 `PROC_ZOMBIE` 的子进程：写回 `exit_code`，关中断 `unhash_proc` + `remove_links`，再 `put_kstack`、`kfree`，返回 0；若它是 `idleproc` 或 `initproc` 则 panic。
- Case 4：有子进程但都未退出：`state = PROC_SLEEPING`、`wait_state = WT_CHILD`，`schedule()`；醒来后若 `PF_EXITING` 置位则 `do_exit(-E_KILLED)`，否则重新查找。
- Case 5：没有符合条件的子进程 → `-E_BAD_PROC`（评测 `do_wait(-1, NULL)`）。
- Requirements：与功能模块四约定，子进程 `do_exit` 先置 `PROC_ZOMBIE` 和 `exit_code`，父进程 `wait_state == WT_CHILD` 时 `wakeup_proc(parent)`；孤儿过继给 `initproc`。

**kernel_execve**
- Post-Condition：内联汇编设 `a0 = SYS_exec`、`a1~a4 = name, len, binary, size`（64 位，用 `ld` 读取）、`a7 = 10`，执行 4 字节的 `ebreak`（`.option norvc`），把 a0 存回 `ret` 并返回。成功时不会返回。clobber 列出 `a0~a4`、`a7` 和 `memory`。

**kernel_execve_ret**
- Post-Condition：`a1 -= 36*REGBYTES`；把 `a0` 处的 36 个字复制到 `a1` 处，从第 35 个字往第 0 个字复制（目标在高地址，两块可能重叠）；`sp = a1`，跳转 `__trapret`。

**user_main**
- Post-Condition：定义了 `TEST` 时 `KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)`，否则 `KERNEL_EXECVE(exit)`；返回即失败，panic。

**init_main**
- Post-Condition：记录 `nr_free_pages()`、`kallocated()`；`kernel_thread(user_main, NULL, 0)`（失败 panic）；`while (do_wait(0, NULL) == 0) schedule();`；打印 `all user-mode processes have quit.`；断言 `initproc` 的 `cptr/yptr/optr` 都为 NULL、`nr_process == 2`、`proc_list` 中只剩 `initproc`、`kallocated()` 不变；打印 `init check memory pass.`。
- Requirements：不要断言空闲页数相等。SLOB 在 forktest 这类同时存在 32 个子进程的场景会多占几页作为缓存，属于正常情况。


---

<!-- prompt:T3-fork-copy.prompt.md -->
# T3 复制用户进程：最终提示词

## fork 时复制父进程的地址空间（do_fork / copy_mm / dup_mmap / copy_range）

[PROMPT]

任务：在 lab5 中实现功能模块三，让用户进程调用 `fork()` 时，内核创建一个与父进程内容相同、但拥有独立物理页的子进程：更新 `code/kern/process/proc.c` 中的 `do_fork`、`copy_mm`；实现 `code/kern/mm/vmm.c` 中的 `dup_mmap` 和 `code/kern/mm/pmm.c` 中的 `copy_range`。代码放在对应的 `lab5 function3 YOUR CODE` 标记处，把 `YOUR CODE` 换成学号 2411264；`do_fork`、`copy_mm` 是 lab4 已有的函数，把整个函数放到它的 `update` 标记之后，lab5 改动的地方用 `【lab5】` 注释标出。直接修改真实文件，保留现有代码、标记和学习注释；不修改 `tools/` 下的评测文件。本模块按“复制内容”实现，`copy_range` 的 `share` 参数留给 Challenge 的 Copy on Write，不使用。每个函数前写中文注释说明流程和失败时的清理。输出：修改内容、流程说明和实际验证结果。

[RELY]

以下摘自框架导入提交 `6377fe4`，省略注释。

`code/kern/process/proc.c`（lab4 版 `do_fork` 已由 T0 填回，见下）：

```c
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}
```

另有 `static int setup_pgdir(struct mm_struct *mm)`（分配一页作页目录，内容复制自 `boot_pgdir_va`，存入 `mm->pgdir`，失败返回 `-E_NO_MEM`）和 `static void put_pgdir(struct mm_struct *mm)`（释放页目录所在的页）。

lab4 的 `do_fork`（T0 填回的版本）：

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    if (nr_process >= MAX_PROCESS) goto fork_out;
    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL) goto fork_out;
    proc->parent = current;
    if (setup_kstack(proc) != 0) goto bad_fork_cleanup_proc;
    if (copy_mm(clone_flags, proc) != 0) goto bad_fork_cleanup_kstack;
    copy_thread(proc, stack, tf);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        list_add(&proc_list, &(proc->list_link));
        nr_process++;
    }
    local_intr_restore(intr_flag);
    wakeup_proc(proc);
    ret = proc->pid;
fork_out:
    return ret;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}
```

`copy_thread(proc, esp, tf)` 把 `*tf` 复制到子进程内核栈顶，设 `a0 = 0`，`esp != 0` 时 `gpr.sp = esp`，并设 `context.ra = forkret`。功能模块一的 `sys_fork` 调用 `do_fork(0, current->tf->gpr.sp, current->tf)`。

`code/libs/unistd.h`：

```c
#define CLONE_VM            0x00000100
```

`code/kern/mm/vmm.h`：

```c
struct vma_struct
{
    struct mm_struct *vm_mm;
    uintptr_t vm_start;
    uintptr_t vm_end;
    uint32_t vm_flags;
    list_entry_t list_link;
};

#define le2vma(le, member) \
    to_struct((le), struct vma_struct, member)

struct mm_struct
{
    list_entry_t mmap_list;
    struct vma_struct *mmap_cache;
    pde_t *pgdir;
    int map_count;
    void *sm_priv;
    int mm_count;
    lock_t mm_lock;
};

struct vma_struct *vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags);
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma);
struct mm_struct *mm_create(void);
void mm_destroy(struct mm_struct *mm);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
void exit_mmap(struct mm_struct *mm);
```

另有内联函数 `mm_count_inc(mm)`（共享计数加 1）、`lock_mm(mm)` / `unlock_mm(mm)`（mm 为 NULL 时不做任何事）。

`dup_mmap` 在 vmm.h 中有声明，但 vmm.c 中没有定义。

`code/kern/mm/pmm.h`、`mmu.h`：

```c
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create);
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);

#define PTSIZE (PGSIZE * NPTEENTRY)
#define PTE_V 0x001
#define PTE_USER (PTE_R | PTE_W | PTE_X | PTE_U | PTE_V)
#define USER_ACCESS(start, end) \
    (USERBASE <= (start) && (start) < (end) && (end) <= USERTOP)
```

另有宏 `alloc_page()`、`free_page(page)`（分配 / 释放一页）和内联函数 `pte2page(pte)`（PTE 指向的 `struct Page`）、`page2kva(page)`（物理页的内核虚拟地址）。`page_insert` 会把页的引用计数加 1；同一位置已有映射时会先移除旧映射。`pmm.c` 中的 `unmap_range` 对“页表不存在”的处理是 `start = ROUNDDOWN(start + PTSIZE, PTSIZE); continue;`。

评测：forktest 连续 fork 32 个子进程，每个打印 `I am child <n>` 后退出，父进程 `wait` 32 次后打印 `forktest pass.`；exit、badarg、spin 等程序也各 fork 一次。

[GUARANTEE]

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);        // 更新
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);              // 更新
int dup_mmap(struct mm_struct *to, struct mm_struct *from);                      // vmm.c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share); // pmm.c
```

[SPECIFICATION]

**do_fork**
- Post-Condition：在 lab4 版本的基础上，`proc->parent = current` 之后断言 `current->wait_state == 0`；关中断区内用 `set_links(proc)` 代替 `list_add(&proc_list, ...)` 和 `nr_process++`（`set_links` 已包含计数，不能重复加）。
- Requirements：失败时的清理顺序不变。

**copy_mm**
- Case 1：`current->mm == NULL`（父进程是内核线程）→ 返回 0，`proc->mm` 保持 NULL。
- Case 2：`clone_flags & CLONE_VM` → 子进程直接使用父进程的 mm。
- Case 3：否则 `mm_create`、`setup_pgdir`，在 `lock_mm(oldmm)` / `unlock_mm(oldmm)` 之间调用 `dup_mmap(mm, oldmm)`。
- Post-Condition：成功时 `mm_count_inc(mm)`，`proc->mm = mm`，`proc->pgdir = PADDR(mm->pgdir)`，返回 0。
- Case 4：`dup_mmap` 失败 → `exit_mmap`、`put_pgdir`、`mm_destroy`；`setup_pgdir` 失败 → `mm_destroy`；返回 `-E_NO_MEM`。

**dup_mmap**
- Pre-Condition：`to`、`from` 非空，`to` 已有页目录且没有 vma。
- Post-Condition：对 `from` 的每个 vma，用相同的 `vm_start`、`vm_end`、`vm_flags` 创建 vma 并 `insert_vma_struct` 到 `to`，再调用 `copy_range(to->pgdir, from->pgdir, vm_start, vm_end, 0)`。返回 0。
- Case 1：`vma_create` 或 `copy_range` 失败 → 返回 `-E_NO_MEM`，已复制的部分由调用者清理。

**copy_range**
- Pre-Condition：`start`、`end` 页对齐，且满足 `USER_ACCESS(start, end)`（用 assert 检查）。
- Post-Condition：`[start, end)` 中 `from` 的每个有效 PTE，在 `to` 中都有同一虚拟地址的映射，指向一个新分配的物理页，内容与父页相同，权限为 `*ptep & PTE_USER`。
- Case 1：`get_pte(from, start, 0)` 返回 NULL → `start = ROUNDDOWN(start + PTSIZE, PTSIZE)`，继续。
- Case 2：PTE 无效 → 跳过这一页。
- Case 3：PTE 有效 → `get_pte(to, start, 1)`（失败返回 `-E_NO_MEM`）；`alloc_page`（失败返回 `-E_NO_MEM`）；用 `page2kva` 得到两页的内核地址，`memcpy` 整页；`page_insert(to, npage, start, perm)`，失败时释放新页并返回错误码。
- Requirements：循环条件为 `start != 0 && start < end`，防止地址回绕；`share` 参数不使用。


---

<!-- prompt:T4-exit-kill.prompt.md -->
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


---

<!-- prompt:T5-cow.prompt.md -->
# T5 Challenge 1：最终提示词

## 一、实现 Copy on Write 与 Dirty COW 模拟

[PROMPT]

任务：在 lab5 的 ucore 中实现 Copy on Write，并在这个实现上模拟 Dirty COW（CVE-2016-5195）漏洞及其修复。具体包括：fork 时父子共享物理页、写入时在缺页中复制；新增一个系统调用 `SYS_cowctl`，供用户程序查询页表项、比较空闲页数，并模拟 Linux 写 `/proc/self/mem` 的“强制写”（分别提供漏洞逻辑和修复逻辑，可注入一次竞争）。新的内核代码放在新文件 `code/kern/mm/cow.c`、`cow.h` 中；内核和用户程序共用的接口放在 `code/libs/cowctl.h`；对 `pmm.c`、`vmm.c`、`trap.c`、`syscall.c`、`mmu.h`、`unistd.h` 和用户库的改动用 `【T5 COW】` 注释标出。COW 要能用编译开关关闭：在 `code/Makefile` 中加 `COW ?= 1`，为 1 时定义 `UCORE_COW`，`make COW=0` 时 fork 回到整页复制。直接修改真实文件，保留现有代码、标记和学习注释；不修改 `tools/` 下的评测文件；不能降低 `make grade` 的得分。注释用中文，说明每个函数的流程和与 Linux 的对应关系。输出：修改内容、页的状态转换说明、实际验证结果。

[RELY]

以下摘自框架导入提交 `6377fe4`，以及功能模块一、三的实现，省略注释。

`code/kern/mm/mmu.h`：

```c
#define PTE_W 0x004
#define PTE_D 0x080
#define PTE_SOFT 0x300
#define PTE_USER (PTE_R | PTE_W | PTE_X | PTE_U | PTE_V)
```

`PTE_SOFT` 对应 RISC-V 页表项的 RSW 位（bit 8、9），硬件忽略，供软件使用。另有内联函数 `pte_create(ppn, type)`，返回 `(ppn << PTE_PPN_SHIFT) | PTE_V | type`。

`code/kern/mm/pmm.h`：

```c
size_t nr_free_pages(void);
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create);
void page_remove(pde_t *pgdir, uintptr_t la);
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);
void tlb_invalidate(pde_t *pgdir, uintptr_t la);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

另有内联函数 `page_ref(page)`、`pte2page(pte)`、`page2ppn(page)`、`page2kva(page)` 和宏 `alloc_page()`、`free_page(page)`。`page_insert` 先把 `page` 的引用计数加 1，若该地址原来映射的是另一个页，就 `page_remove` 旧映射（旧页引用计数减 1，减到 0 时释放），然后写入新的页表项并刷新 TLB。进程退出时 `exit_mmap` 调用 `unmap_range`，对每个有效页表项把物理页引用计数减 1、减到 0 时释放。

功能模块三的 `copy_range` 对 `[start, end)` 逐页处理：页表不存在时按 `PTSIZE` 跳过，PTE 无效时跳过；PTE 有效时取 `perm = *ptep & PTE_USER`、`page = pte2page(*ptep)`，为子进程 `alloc_page` 一个新页、`memcpy` 整页内容、`page_insert(to, npage, start, perm)`。`share` 参数未使用。`dup_mmap`（`vmm.c`）对父进程的每个 vma 调用 `copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, share)`，其中 `bool share = 0;`。

`code/kern/mm/vmm.h`：

```c
#define VM_READ 0x00000001
#define VM_WRITE 0x00000002
struct vma_struct *find_vma(struct mm_struct *mm, uintptr_t addr);
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);
```

`find_vma` 返回满足 `vm_start <= addr < vm_end` 的 vma，找不到返回 NULL。`copy_to_user` 先用 `user_mem_check` 检查目标区间在可写 vma 内，再在内核态直接 `memcpy` 到用户地址（`sstatus.SUM` 已置位）。功能模块二的 `do_wait` 也在内核态直接写用户传入的 `code_store`。

`code/libs/riscv.h`：

```c
#define CAUSE_STORE_PAGE_FAULT 0xf
```

功能模块一的 `exception_handler`（`trap.c`）中，取指、读、写的不对齐、访问错误和缺页（包括 `CAUSE_STORE_PAGE_FAULT`）共用一个分支：来自用户态时打印原因并 `do_exit(-E_KILLED)`，来自内核态时 `print_trapframe` 后 `panic`；`exception_handler` 末尾的通用代码会让 `epc` 跳过出错指令，所以“处理完缺页、重新执行该指令”必须直接 `return`。`trap()` 在调用 `trap_dispatch` 前把 `current->tf` 设为本次的 trapframe。

`code/kern/syscall/syscall.c` 的分发表按调用号下标初始化，系统调用把 `a1~a5` 依次放在 `arg[0..4]`；`code/libs/unistd.h` 中最大的调用号是 `SYS_pgdir = 31`。用户库 `user/libs/syscall.c` 的 `syscall(num, ...)` 最多传 5 个参数。

`code/Makefile`：

```makefile
CFLAGS	+= -fno-builtin -Wall -nostdinc $(DEFS)
```

[GUARANTEE]

```c
// code/kern/mm/cow.c
int cow_copy_page(pde_t *pgdir, uintptr_t la, uint32_t perm);
int do_pgfault(struct mm_struct *mm, uint64_t cause, uintptr_t addr);
int do_cowctl(int cmd, uintptr_t addr, uintptr_t arg, uint32_t flags);
static int cow_force_write(struct mm_struct *mm, uintptr_t addr, uint8_t val, uint32_t flags);
// code/kern/mm/pmm.c：copy_range 增加 share = 1 分支；code/kern/mm/vmm.c：dup_mmap 中 share = COW_ENABLED
// code/kern/trap/trap.c：CAUSE_STORE_PAGE_FAULT 先交给 do_pgfault
// code/libs/unistd.h：#define SYS_cowctl 32；code/libs/cowctl.h：COW_CMD_*、COW_FW_*、struct cow_pte_info
// 用户库：int cowctl(int cmd, const void *addr, uintptr_t arg, uint32_t flags);
```

[SPECIFICATION]

**标记位**
- `mmu.h` 新增 `PTE_COW 0x100`（RSW 的 bit 8），表示“写时复制共享页”。物理页的共享程度用已有的引用计数 `page_ref` 表示。

**copy_range（share = 1）**
- Case 1：父进程 PTE 带 `PTE_W` 或 `PTE_COW` → 父进程 PTE 改为 `(perm & ~PTE_W) | PTE_COW` 并 `tlb_invalidate(from, start)`（fork 在父进程上下文执行）；子进程用同样的权限 `page_insert` 同一物理页。
- Case 2：只读页（代码、只读数据）→ 不加 `PTE_COW`，子进程以原权限映射同一物理页。
- Requirements：不分配数据页；`share = 0` 的复制路径保持不变。

**cow_copy_page**
- Pre-Condition：`la` 在 `pgdir` 中有有效映射。
- Case 1：物理页引用计数为 1 → 直接把页表项改成 `pte_create(page2ppn(page), perm)` 并刷新 TLB（复用，不复制）。
- Case 2：引用计数大于 1 → `alloc_page`、复制整页、`page_insert(pgdir, npage, la, perm)`；`page_insert` 失败时释放新页。
- 返回 0；无映射 `-E_INVAL`；分配失败 `-E_NO_MEM`。

**do_pgfault**
- Pre-Condition：`cause == CAUSE_STORE_PAGE_FAULT`，`addr` 在 `mm` 的某个 `VM_WRITE` vma 内，PTE 有效且带 `PTE_COW`。
- Post-Condition：调用 `cow_copy_page(pgdir, la, (*ptep & PTE_USER) | PTE_W)`，这一页变为私有可写、清除 `PTE_COW`，返回 0。
- Case 1：PTE 已经可写（TLB 中残留旧翻译）→ 刷新 TLB，返回 0。
- Case 2：其余情况（不是写缺页、地址不在 vma 内、vma 不可写、PTE 无效、没有 `PTE_COW`）→ 返回 `-E_INVAL`。

**exception_handler**
- `CAUSE_STORE_PAGE_FAULT` 单独成为一个 case：`current` 和 `current->mm` 非空且 `do_pgfault(current->mm, tf->cause, tf->tval) == 0` 时直接 `return`；否则落入原来的访存错误分支。不区分用户态和内核态，因为内核代替用户写用户内存时也会写到 COW 页。

**cow_force_write（模拟 get_user_pages(FOLL_WRITE | FOLL_FORCE)）**
- Pre-Condition：`addr` 落在某个 vma 内（只读 vma 也允许）。
- 循环：查页表项（无效返回 `-E_INVAL`）；若不要求写，或页表项满足“`PTE_W`，或（`foll_cow` 且带 `PTE_D` 且无 `PTE_COW`）”，就跳出循环写入；否则打破 COW：可写 vma 用 `perm | PTE_W`，只读 vma 用 `(perm & ~PTE_W) | PTE_D`，调用 `cow_copy_page`。
- Case 1（`COW_FW_BUGGY`）：打破 COW 后把“要求写”去掉。
- Case 2（修复）：打破 COW 后置 `foll_cow`，继续要求写。
- Case 3（`COW_FW_RACE`）：第一次打破 COW 且确实换了新页后，执行一次 `cow_race_zap`：`page_insert` 把页表项恢复成原始页和原来的权限（模拟另一线程 `madvise(MADV_DONTNEED)` 后重新缺页）。
- Post-Condition：通过 `page2kva` 把字节写进最终找到的物理页。漏洞逻辑 + 竞争时写进的是共享的原始只读页；修复逻辑下总是写进私有副本。
- Requirements：循环轮数设上限，防止死循环。

**do_cowctl**
- `COW_CMD_ENABLED` 返回 `COW_ENABLED`；`COW_CMD_NR_FREE` 返回 `nr_free_pages()`；`COW_CMD_QUERY` 把 `{pa, flags（页表项低 10 位）, ref}` 用 `copy_to_user` 写到 `arg`；`COW_CMD_FORCE_WRITE` 调用 `cow_force_write`。地址无效返回 `-E_INVAL`。
- `cowctl.h` 中给用户程序用的位定义要与 `mmu.h` 一致，用 `static_assert` 核对。

验证：`make` 零警告；默认（COW=1）`make grade` 130/130；`make COW=0` 也能编译运行；forktree、waitkill 正常。

## 二、为 COW 和 Dirty COW 设计测试程序

[PROMPT]

任务：为上面实现的 Copy on Write 和 Dirty COW 模拟编写两个用户测试程序 `code/user/cowtest.c`、`code/user/dirtycow.c`，用 `make build-<程序名> && make qemu` 运行。测试要直接检查页表项和引用计数，而不只是检查变量的值；用 `assert` 判断，失败时进程 panic。两个程序都要在 `make COW=0` 下正常结束（cowtest 跳过 COW 专有的检查）。直接新建文件，不修改内核和评测文件。输出：测试覆盖的状态转换、两种编译开关下的实际输出。

[RELY]

用户库（`user/libs/ulib.h`、`stdio.h`）：

```c
void __noreturn exit(int error_code);
int fork(void);
int waitpid(int pid, int *store);
void yield(void);
int cowctl(int cmd, const void *addr, uintptr_t arg, uint32_t flags);
```

`cprintf`、`assert`（失败时 panic，进程以非 0 退出码结束）可用。`code/libs/cowctl.h` 中：`COW_CMD_ENABLED`、`COW_CMD_NR_FREE`、`COW_CMD_QUERY`（把 `struct cow_pte_info { uint64_t pa; uint32_t flags; int32_t ref; }` 写到 `arg`）、`COW_CMD_FORCE_WRITE`（把字节 `arg` 强制写进 `addr`）；`COW_FW_BUGGY`、`COW_FW_RACE`；`COW_PTE_R/W/X/D/COW` 等页表项位。

内核行为：fork 时可写页变为只读 + `PTE_COW` 共享，只读页只读共享；写 COW 页时，引用计数大于 1 复制、等于 1 复用；`COW_CMD_QUERY` 用 `copy_to_user` 在内核态写结果；用户写只读页会被内核以 `-E_KILLED` 结束；进程用 `exit(code)` 返回的退出码可以由父进程 `waitpid` 取回。用户程序的 `.data`、`.rodata` 各是一个 LOAD 段，用 `__attribute__((aligned(4096)))` 可以让一个数组独占一页。

[GUARANTEE]

- `cowtest`：依次验证 fork 后共享（同一物理页、只读 + COW、引用计数 2）、内核态写 COW 页、子进程写后复制（父进程不受影响）、最后一个持有者写时复用、三方共享（引用计数 3 → 2）、只读页只读共享且写入仍被杀；并打印一次 fork 用掉的空闲页数，便于与 `COW=0` 比较。最后输出 `cowtest pass.`。
- `dirtycow`：对 `.rodata` 中独占一页的只读字符串，由子进程强制写，依次运行“漏洞逻辑无竞争”“修复逻辑有竞争”“漏洞逻辑有竞争”三个场景，打印子进程和父进程各自看到的内容，判断原始只读页是否被改。

[SPECIFICATION]

**cowtest**
- Pre-Condition：`COW_CMD_ENABLED` 为 0 时只打印 fork 用页数后返回。
- Case 1：父进程写 `data[0]` 后查询为私有可写；fork 后子进程查询：物理页与父进程相同，`PTE_COW` 置位、`PTE_W` 清除，引用计数 2。
- Case 2：子进程查询结果写到另一个仍是 COW 共享的页 `out`：之后 `out` 变为私有可写、物理页改变，且写入的结果正确。
- Case 3：子进程写 `data[0]` → 新物理页、私有可写；父进程等子进程退出后：值仍为原值，物理页不变，仍带 `PTE_COW`，引用计数 1。
- Case 4：父进程再写 → 物理页不变，私有可写。
- Case 5：连续 fork 两个子进程，第一个子进程等引用计数到 3 后写入并退出；第二个子进程等引用计数离开 3 后检查：仍是原物理页、COW、引用计数 2、值不变。不能用固定次数的 `yield` 假设调度顺序。
- Case 6：fork 后子进程查询 `.rodata` 页：同一物理页、无 `PTE_W` 和 `PTE_COW`、引用计数 2；子进程写它应被杀死，父进程 `waitpid` 得到非 0 退出码，内容不变。
- Requirements：被测变量用 `volatile` 或通过指针读取，防止编译器把常量折叠掉。

**dirtycow**
- 每个场景 fork 一个子进程：`cowctl(COW_CMD_FORCE_WRITE, secret, 'X', flags)` 后以自己看到的 `secret[0]` 作为退出码；父进程打印子进程和自己看到的字符。
- 场景顺序：漏洞逻辑无竞争、修复逻辑有竞争（两者之后父进程看到的仍是原字符，用 `assert` 检查），最后漏洞逻辑有竞争（会改坏共享页，所以放在最后）。
- 在 `COW=0` 下只读页不共享，三个场景都不会改到父进程的页。

---

<!-- prompt:T6-gdb-ecall.prompt.md -->
## T6 分支任务最终提示词：双 GDB 调试 getpid 与异常返回

以下按本次实际完成的调试整理，用于复现与分析；不将其描述成最初逐字输入的提示词。

```text
[PROMPT]
任务：在 Lab5 的 WSL、QEMU 4.1.1 双 GDB 环境中，以 hello 用户程序的
getpid 为对象，指导观察 ecall 进入内核及 sret 返回用户态，并整理报告。
操作要求：终端 1 运行 make debug，终端 2 的普通 GDB 附加 QEMU，
终端 3 的 RISC-V GDB 用 make gdb 调试 ucore。先读取仓库真实代码，
每一步明确终端、命令、预期值和停止条件；命令简洁，不修改内核与评测脚本。
输出要求：写入 report/sections/T6-gdb-ecall.md，图片引用 report/images/
已有的 T6-priv-change.png、T6-sret.png；区分截图实测与源码分析。

[RELY]
仓库现有上下文（代码中的说明注释省略）：
code/libs/unistd.h：
#define SYS_getpid          18

code/user/libs/ulib.c：
int getpid(void) {return sys_getpid();}

code/user/libs/syscall.c：
int sys_getpid(void) {return syscall(SYS_getpid);}

code/kern/trap/trapentry.S：
    .globl __trapret
__trapret:
    RESTORE_ALL
    sret

QEMU 4.1.1 需阅读的接口：
void QEMU_NORETURN riscv_raise_exception(CPURISCVState *env,
                                       uint32_t exception, uintptr_t pc);
void riscv_cpu_do_interrupt(CPUState *cs);
target_ulong helper_sret(CPURISCVState *env, target_ulong cpu_pc_deb);

调试材料：
- 当前默认 exit 用户程序未调用 getpid；hello 程序调用了 getpid。
- ECALL 截图：ecall 地址 0x8000a0，priv 从 0 变为 1，scause=8，
  sepc=0x8000a0，进入内核后的 pc=0xffffffffc0200f14。
- SRET 截图：sret 地址 0xffffffffc0200fda，执行前 a0=2；helper 返回前
  priv=0、retpc=0x8000a4；客户机单步后 pc=0x8000a4，当前指令 sd a0,28(sp)。
- 启动输出 hello 的 pid=2；截图未保留 ecall 入口 a0=18 的读数。

[GUARANTEE]
必须回答并交付：
1. 如何选择 hello、加载用户符号、停在 getpid 的 ecall 尚未执行的位置。
2. riscv_raise_exception 与 riscv_cpu_do_interrupt 各自完成什么，
   怎样验证 U→S、异常原因、保存地址和入口 PC。
3. ucore 如何推进 tf->epc、分发 getpid、写回返回值及恢复寄存器。
4. 如何停在 sret、跟踪 helper_sret，验证 S→U 和实际返回的 PC。
5. TCG 指令翻译的阶段、TB 缓存与 helper 的作用；与 Lab2 MMU 地址翻译的关系。
6. 根据真实对话与截图记录问题、原因、调整和大模型协作过程。

[SPECIFICATION]
Pre-Condition：能启动带调试符号的 QEMU 4.1.1，能编译 hello 并连接双 GDB；
调试时以实际 ELF、源码行号、反汇编和截图为准。
Post-Condition：报告解释一次 getpid 的完整往返，包含两张截图、观察值表、
关键源码流程、TCG 分析和真实迭代记录；文档中的图片链接有效。
Case 1：尚未选择 hello 时，先 make build-hello，再 make debug，重新连接双 GDB。
Case 2：客户机停在 ecall 后，先暂停宿主机 QEMU，设置异常断点并继续，
        再在客户机执行 si；用一次性断点避免持续干扰后续指令。
Case 3：进入内核的完成条件是 priv=1、scause=8、sepc 为 ecall 地址、pc 指向异常入口。
Case 4：helper_sret 停在 return retpc 前只能证明恢复状态和返回目标；
        还须恢复 QEMU，等客户机 si 完成，确认 pc 等于原 ecall 地址加 4。
Case 5：局部变量显示 syscall(num=2) 时，不据此倒推入口调用号；
        说明 a0 返回值与优化调试信息的区别，不伪造入口寄存器值。
Requirements：逐条输入 GDB 命令；反汇编用 x/i，不用 p/i；
按 QEMU 4.1.1 源码解释 SPIE 清零，不混用其他版本的行为；
未实际截获 trans_ecall/trans_sret 时，将翻译阶段标明为源码阅读；
引用课程指导书和 QEMU v4.1.1 官方源码，禁止虚构额外测试或截图。
```
