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
