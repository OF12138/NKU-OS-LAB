## 功能模块二：创建加载第一个用户进程

**负责人：** 2411264-张远（openfar）

### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/process/proc.c
static struct proc_struct *alloc_proc(void);                             // 更新
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);  // 更新
static int init_main(void *arg);                                         // 更新
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
// kern/trap/trapentry.S（框架中没有，本模块新增）
void kernel_execve_ret(struct trapframe *tf, uintptr_t kstacktop);
```

**功能说明：**

lab4 结束时系统里只有两个内核线程。本模块要让第一个用户程序跑起来：`initproc`（pid 1）创建内核线程 `user_main`（pid 2），`user_main` 把自己“换成”链接在内核镜像中的用户程序，经一次 trap 返回进入 U 态；用户程序结束后，`initproc` 把它回收，并检查系统恢复到了创建之前的状态。整个过程如图 2-1 所示。

<p align="center"><img src="../images/T2-first-user.png" width="95%"></p>
<p align="center">图 2-1　第一个用户进程的创建、装载与进入用户态</p>

**1. 进程控制块的新字段。** lab5 的 `proc_struct` 新增了 `exit_code`、`wait_state` 和描述进程关系的 `cptr`（最年轻的子进程）、`yptr`（更年轻的兄弟）、`optr`（更老的兄弟）。`alloc_proc` 把它们分别初始化为 0 和 NULL。`do_wait` 和 `do_exit` 都依赖这几个字段，不能留下 `kmalloc` 返回的旧数据。`kernel_thread` 调用 `do_fork` 时加上 `CLONE_VM`，表示内核线程和父进程共享地址空间。它们的 `mm` 都是 NULL，`copy_mm` 不需要复制。

**2. 内核线程怎样进入用户态。** 从内核进入用户态只有一条路：在 trapframe 里准备好用户态的寄存器（`SPP = 0`、`epc` 为用户程序入口、`sp` 为用户栈），再执行 `sret`。`user_main` 自己也是内核线程，不能直接 `sret`，所以 `kernel_execve` 先人为地制造一次 trap，再借这次 trap 的返回路径进入用户态：

| 步骤 | 位置 | 做了什么 |
|---|---|---|
| ① | `kernel_execve` | `a0 = SYS_exec`，`a1~a4` 为程序名、名字长度、ELF 映像地址、大小，`a7 = 10`，执行 `ebreak` |
| ② | `__alltraps` | 来自 S 态，`sscratch` 为 0，trapframe 压在 `user_main` 当前的内核栈上 |
| ③ | `exception_handler`（功能模块一） | 断点且 `a7 == 10`：`epc += 4`，调用 `syscall()`，分发到 `sys_exec` → `do_execve` |
| ④ | `do_execve` → `load_icode` | 建立新地址空间，把 trapframe 改写成用户程序的初始状态 |
| ⑤ | `kernel_execve_ret` | 把 trapframe 搬到本进程内核栈的最顶端，`sp` 指向它，跳到 `__trapret` |
| ⑥ | `__trapret` | `RESTORE_ALL` 看到 `SPP = 0`，把栈顶写入 `sscratch`，`sret` 进入用户程序 |

用 `ebreak` 而不用 `ecall`，是因为 S 态执行 `ecall` 会陷入 M 态的 OpenSBI，到不了内核的 trap 入口。`a7 = 10` 是和 `exception_handler` 约定的标记，用来区分普通断点。`ebreak` 放在 `.option norvc` 里，保证它占 4 字节，与 `epc += 4` 一致。名字长度和指针都是 64 位，内联汇编用 `ld` 读取。

lab5 框架没有提供 `kernel_execve_ret`，本模块在 `trapentry.S` 中补上了它。第②步的 trapframe 位于内核栈中间，下面是 `kernel_execve` 等函数的栈帧。这些函数不会再返回，如果直接在原处 `sret`，`RESTORE_ALL` 会把这个中间位置当作以后用户态 trap 的栈顶，上方的空间就浪费了。搬到栈顶后，整块 8 KiB 内核栈都留给这个用户进程。搬运时目标地址比源地址高，两块区域可能重叠，所以从最后一个字往前复制。

**3. `load_icode`：装载 ELF 映像。** 用户程序在编译时被链接进内核镜像（`_binary_obj___user_<程序名>_out_start`），`load_icode` 直接从内存解析它：

1. `mm_create` 和 `setup_pgdir` 新建地址空间，页目录从内核页表复制而来，所以内核部分的映射与所有进程相同；
2. 检查 ELF 魔数，然后逐个处理 `p_type == ELF_PT_LOAD` 的程序段。先用 `mm_map` 登记 vma，权限来自段的 R/W/X 标志；页表项权限为 `PTE_U | PTE_V` 加对应的 R/W/X。RISC-V 不允许“可写但不可读”的页表项，所以可写时同时给 `PTE_R`；
3. 对段覆盖的每一页：新分配的页先整页清零，再把落在这一页里的文件内容复制进去。`[p_va + p_filesz, p_va + p_memsz)` 是 bss，靠清零自然得到 0。本实验没有按需调页，所有页都在这里一次映射好；
4. 登记 1 MiB 的用户栈 vma `[USTACKTOP - USTACKSIZE, USTACKTOP)`，预先映射栈顶 4 页；
5. `current->mm`、`current->pgdir` 指向新地址空间，`lsatp` 立即切换页表；
6. 把 trapframe 清零后设置：`gpr.sp = USTACKTOP`；`epc = e_entry`；`status` 清 `SPP`（`sret` 回 U 态），置 `SPIE`（`sret` 时 `SIE ← 1`，用户态开中断，时钟中断才能抢占 spin 这类死循环），清 `SIE`（恢复寄存器到 `sret` 之间不被打断）。

任何一步失败都按 `exit_mmap` → `put_pgdir` → `mm_destroy` 的逆序释放，返回 `-E_NO_MEM` 或 `-E_INVAL_ELF`。

**4. `do_execve`：替换当前程序。** 它先用 `user_mem_check` 检查 `name` 可读，并把名字复制到内核局部数组，因为旧地址空间马上就要释放。然后回收旧 `mm`：先切回内核页表，`mm_count_dec` 减到 0 才真正释放，最后调用 `load_icode`。装载失败时旧程序已经不存在，只能 `do_exit`。第一个用户进程由内核线程变来，旧 `mm` 为 NULL，回收这一步直接跳过。

**5. `do_wait` 与 `init_main`：回收子进程。** `do_wait(pid, code_store)` 的 `pid` 为 0 时等待任意子进程，沿 `cptr` → `optr` 遍历；`pid` 不为 0 时只认父进程是自己的那一个。处理分三种情况：

| 情况 | 处理 |
|---|---|
| 找到 `PROC_ZOMBIE` 的子进程 | 写回退出码；关中断执行 `unhash_proc` 和 `remove_links`；释放内核栈和 PCB；返回 0 |
| 有子进程但都没退出 | `state = PROC_SLEEPING`，`wait_state = WT_CHILD`，`schedule()`；醒来后若已被 kill 则 `do_exit`，否则重新查找 |
| 没有符合条件的子进程 | 返回 `-E_BAD_PROC` |

子进程的用户内存在它自己 `do_exit` 时就已释放，但内核栈和 PCB 不能自己释放（`do_exit` 还在用这个内核栈），所以留给父进程在这里回收。`code_store` 是用户指针，写入前先检查当前进程对它可写；badarg 测例传入 `0xC0000000`，得到 `-E_INVAL`。

`do_wait` 和功能模块四的 `do_exit` 必须遵守同一套约定：子进程先置 `PROC_ZOMBIE` 并保存 `exit_code`；如果父进程正以 `WT_CHILD` 等待，就把它唤醒；子进程自己的孩子过继给 `initproc`。

`init_main` 记录当前的空闲页数和 `kallocated()`，创建 `user_main`，然后 `while (do_wait(0, NULL) == 0) schedule();`，直到再也没有子进程。最后断言：`initproc` 没有子进程，也没有兄弟；`nr_process == 2`，即只剩 idle 和 init；`proc_list` 中只剩 `initproc`。全部通过后打印 `init check memory pass.`。

### 最终提示词

<!-- include:T2-first-user.prompt.md -->

### 实现迭代过程

本模块经过一轮生成，测试中发现两个问题，各迭代一次。

#### 第一次迭代：生成前核对框架

**遇到的问题：**
- 原版 ucore 的 `kernel_execve` 在 `ebreak` 返回后调用汇编函数 `kernel_execve_ret`，但本框架的 `trapentry.S` 中没有这个函数，全仓库也找不到它的声明。
- 原版内联汇编用 `lw` 读取 `name`、`binary` 等 64 位参数，会截掉内核地址 `0xffffffffc02xxxxx` 的高 32 位。
- 生成代码后 `make` 只剩两个链接错误：`undefined reference to 'do_yield'` 和 `undefined reference to 'do_kill'`（`syscall.c` 引用了它们，属于功能模块四，尚未实现），所以无法直接运行和评测。

**问题解决策略：**
- 在 [GUARANTEE] 中加入 `kernel_execve_ret`，在 [SPECIFICATION] 中写明它的行为：搬到栈顶、从高地址往低地址复制、跳到 `__trapret`。同时在 [RELY] 中写明 T0 的 `RESTORE_ALL` 会在 `SPP = 0` 时设置 `sscratch`。
- [SPECIFICATION] 要求用 `ld` 读取参数，并且 `ebreak` 必须是 4 字节。
- 不改提示词。在 WSL 导出的独立副本里临时补上 `do_exit`、`do_yield`、`do_kill` 的实现，只用于验证，不提交。

#### 第二次迭代：make grade 两项失败

**遇到的问题：**
- 第一次 `make grade` 得 116/130，有两项失败：
  ```
  divzero:   -check result: WRONG   !! error: missing 'value is -1.'
  forktest:  -check result: WRONG   !! error: missing 'init check memory pass.'
  ```
- forktest 的输出停在 `assertion failed: nr_free_pages_store == nr_free_pages()`。在副本中打印前后的空闲页数：forktest 为 31584 → 31581，exit、yield、badarg 都是 31584 → 31584。只有同时存在 32 个子进程的 forktest 少了 3 页。查看 `kmalloc.c` 后确认原因：SLOB 分配器在小对象不够时会整页扩充空闲区，`kfree` 之后不把这些页还给物理内存管理器。32 个子进程的 PCB、`mm_struct`、vma 加起来正好需要三四页，所以少的这 3 页是分配器缓存，不是泄漏。
- divzero 输出 `value is 0.`。反汇编 `user/divzero.o` 发现 gcc 15 没有生成 `div` 指令，而是生成了 `addiw a5,a4,1; sltiu a5,a5,3`：除以 0 在 C 里是未定义行为，编译器把 `1 / x` 改写成了 `(x + 1 < 3) ? x : 0`。

**问题解决策略：**
- [SPECIFICATION] 的 `init_main` 改为：不断言空闲页数相等（`Requirements` 中写明 SLOB 缓存的原因），保留进程关系和 `kallocated()` 的断言。
- divzero 与提示词无关，属于编译配置：在 Makefile 中给用户程序加上 `-fnon-call-exceptions`。gcc 只在这个选项关闭时才做上述改写，打开后会保留 `div` 指令，得到 RISC-V 硬件除以 0 的结果 -1。

**最终结果：**

- ✅ 编译零警告；
- ✅ 在补上临时功能模块四的副本中，`make grade` 得 130/130；
- ✅ 未计分的 waitkill、forktree 也正常结束，并打印 `init check memory pass.`；faultread、testbss 越界访问时进程被结束，内核继续运行。

**关键改进点总结：**
1. [RELY] 中写明框架缺少的函数（`kernel_execve_ret`）和 T0 对 `RESTORE_ALL` 的修改，避免 AI 照搬原版代码而链接失败。
2. [SPECIFICATION] 中写明 64 位参数和 4 字节 `ebreak` 的要求，以及 SLOB 缓存对内存检查的影响。
