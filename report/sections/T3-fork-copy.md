## 功能模块三：复制用户进程

**负责人：** 2411264-张远（openfar）

### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/process/proc.c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);   // 更新
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);         // 更新
// kern/mm/vmm.c
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
// kern/mm/pmm.c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

**功能说明：**

用户程序调用 `fork()` 后，内核要创建一个子进程：它和父进程有相同的地址空间内容、相同的寄存器现场，只有 `fork` 的返回值不同（父进程得到子进程的 pid，子进程得到 0）。之后两者各自运行，互不影响。lab4 的 `do_fork` 已经能创建内核线程，本模块补上两部分：一是复制用户地址空间，二是维护父子、兄弟关系。整个过程如图 3-1 所示。

<p align="center"><img src="../images/T3-fork-copy.png" width="95%"></p>
<p align="center">图 3-1　fork 的内核路径与地址空间的复制</p>

**1. 从 `fork()` 到 `do_fork`。** 用户态 `fork()` 执行 `ecall`（`a0 = SYS_fork`），trap 把父进程的现场保存在 trapframe 中。功能模块一的 `sys_fork` 以父进程 trapframe 中的用户栈指针 `gpr.sp` 作为子进程的栈，调用 `do_fork(0, stack, tf)`。lab5 中 `do_fork` 有三处改动：

| 改动 | 原因 |
|---|---|
| `proc->parent = current` 之后断言 `current->wait_state == 0` | 正在执行 fork 的父进程一定在运行，不可能正处于 `do_wait` 的睡眠中 |
| `copy_mm` 真正复制地址空间 | lab4 只有内核线程，`copy_mm` 是空操作 |
| 用 `set_links` 代替 `list_add` + `nr_process++` | `set_links` 在挂入 `proc_list` 并计数的同时，把子进程接到父进程的 `cptr` 链头，更新兄弟指针；`do_wait` 和 `do_exit` 靠这些指针找子进程。它已经包含计数，不能再自己加 1 |

`copy_thread` 沿用 lab4 的实现：把父进程的 trapframe 复制到子进程内核栈顶，令 `a0 = 0`、`sp = stack`，并让子进程第一次被调度时从 `forkret` 出发。父进程从 `do_fork` 拿到子进程的 pid，经 `syscall` 写回 `a0` 后返回用户态。子进程被调度时经 `__trapret` 执行 `sret`，同样回到 `ecall` 的下一条指令，`a0` 为 0。forktest 中 `if ((pid = fork()) == 0)` 就是靠这个区别分开父子两条路径的。

**2. `copy_mm`：共享还是复制。**

| 情况 | 处理 |
|---|---|
| `current->mm == NULL`（父进程是内核线程，例如 `initproc` 创建 `user_main`） | 没有用户地址空间可复制，返回 0 |
| `clone_flags` 含 `CLONE_VM` | 父子共享同一个 mm（线程语义），只增加共享计数 |
| 普通 fork | `mm_create` + `setup_pgdir` 新建地址空间；`lock_mm` 锁住父进程的 mm，调用 `dup_mmap` 复制，再解锁 |

成功时 `mm_count_inc`，并设 `proc->pgdir = PADDR(mm->pgdir)`；以后 `proc_run` 切换到子进程时，就把这个物理地址写入 satp。`dup_mmap` 可能复制到一半就失败，此时依次用 `exit_mmap`（释放已映射的页和页表页）、`put_pgdir`、`mm_destroy` 清理，返回 `-E_NO_MEM`。`do_fork` 再释放内核栈和 PCB。

**3. `dup_mmap`：复制 vma。** 框架在 `vmm.h` 中声明了 `dup_mmap`，`vmm.c` 中却没有它的定义，本模块补上了。它遍历父进程的 vma 链表，对每个 vma 用相同的区间和权限 `vma_create` 一份，`insert_vma_struct` 到子进程的 mm 中，再调用 `copy_range` 复制这段区间里的页。`insert_vma_struct` 按起始地址把 vma 插到有序位置，所以子进程的 vma 链表与父进程顺序相同，权限也一致。

**4. `copy_range`：逐页复制。** 对 `[start, end)` 中的每一页，分三种情况：

| 父进程页表中的情况 | 处理 |
|---|---|
| 这一页所在的页表都不存在（`get_pte(from, start, 0)` 返回 NULL） | 整个页表覆盖的 2 MiB 都没有映射，直接跳到下一个 `PTSIZE` 边界 |
| PTE 无效 | 子进程也不映射，跳过 |
| PTE 有效 | 在子进程页表中取得（必要时新建）对应的 PTE；`alloc_page` 分配新页，`memcpy` 整页复制；`page_insert` 以相同的用户权限（`*ptep & PTE_USER`）映射到同一虚拟地址 |

复制时，内核通过 `page2kva` 访问父页和新页。内核的直接映射区覆盖全部物理内存，所以不需要切换到哪个进程的页表。`page_insert` 会把新页的引用计数加到 1；子进程退出时，`exit_mmap` 中的 `unmap_range` 把它减回 0 并释放。循环条件中的 `start != 0` 防止地址加到 2^64 后回绕。`share` 参数留给 Challenge 1 的 Copy on Write：共享时不复制页，而是让父子映射同一物理页并去掉写权限。本模块不使用它。

复制完成后，父子进程同一个虚拟地址对应不同的物理页，内容相同，之后的写入互不可见。代价是 fork 时要复制全部已映射的页：每个用户进程有程序段和 4 页用户栈，forktest 的 32 次 fork 都要逐页复制。

### 最终提示词

<!-- include:T3-fork-copy.prompt.md -->

### 实现迭代过程

本模块的代码一次生成后没有修改，验证分两步进行。

#### 第一次迭代：生成前核对框架

**遇到的问题：**
- lab4 的 `do_fork` 用 `list_add` 挂入 `proc_list` 并自己执行 `nr_process++`，而 lab5 框架的 `set_links` 也会执行 `nr_process++`。两者同时保留会重复计数，`init_main` 最后的 `assert(nr_process == 2)` 就会失败。
- 框架只声明了 `dup_mmap`，没有定义；`copy_range` 也只留了标记。

**问题解决策略：**
- 在 [RELY] 中给出 `set_links` 和 lab4 版 `do_fork` 的原文，[SPECIFICATION] 中写明“用 `set_links` 代替 `list_add` 和 `nr_process++`”。
- 在 [RELY] 中写明 `dup_mmap` 只有声明，并给出 `unmap_range` 跳过空页表的写法，让 `copy_range` 采用同样的遍历方式。

#### 第二次迭代：验证复制没有泄漏内存

**遇到的问题：**
- 功能模块四尚未实现，链接缺少 `do_yield`、`do_kill`。在 WSL 副本中临时补上功能模块四后，`make grade` 中 exit、badarg、spin 都通过，forktest 却停在 `init_main` 的空闲页断言上。
- 为了确认问题不在 fork 的复制路径上，在副本中打印了回收前后的空闲页数：exit、yield、badarg 都是 31584 → 31584，fork 一次、退出、回收后页数完全恢复，说明 `copy_range` 复制的页和 `copy_mm` 新建的页表都被释放了。只有 forktest 少 3 页，原因是 SLOB 分配器缓存了扩充的页（分析见功能模块二的第二次迭代）。

**问题解决策略：**
- 本模块的提示词不需要修改；`init_main` 的检查在功能模块二中调整。

**最终结果：**

- ✅ 编译零警告；
- ✅ 在补上临时功能模块四的副本中，`make grade` 得 130/130，forktest 依次打印 `I am child 31` 至 `I am child 0` 和 `forktest pass.`；
- ✅ 未计分的 forktree（递归 fork 出一棵进程树）也正常结束，打印 `init check memory pass.`。

**关键改进点总结：**
1. [RELY] 中给出 lab4 `do_fork` 与 `set_links` 的原文，明确两者都会计数，避免重复执行 `nr_process++`。
2. [SPECIFICATION] 中逐条列出 `copy_range` 对三种 PTE 情况的处理，以及 `copy_mm` 各个失败分支的清理顺序。
