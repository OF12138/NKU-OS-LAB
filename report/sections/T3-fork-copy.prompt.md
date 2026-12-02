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
