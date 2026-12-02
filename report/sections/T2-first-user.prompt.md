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
