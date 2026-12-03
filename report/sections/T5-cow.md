## Challenge 1：Copy on Write 与 Dirty COW

**负责人：** 2411264-张远（openfar）

### 设计目标

功能模块三的 fork 会把父进程所有已映射的页逐页复制一份。这样做开销大：forktest 连续 fork 32 次，每次都要复制程序段和 4 页用户栈；而子进程往往很快就 `exit`，或者在真实系统中马上 `exec` 换掉整个地址空间，复制出来的页大多没被写过。Copy on Write（COW，写时复制）的做法是：fork 时只让子进程映射父进程的物理页，并且把这些页设为只读；等到某一方真的写某一页时，在写缺页中再复制这一页。

本实现满足三点要求：

1. 不改变进程看到的语义：父子各自写入，对方看不到；只读页仍然不能写。
2. 不降低 `make grade` 的得分。COW 用编译开关隔离：`code/Makefile` 中 `COW ?= 1`（默认开启，定义 `UCORE_COW`），`make COW=0` 时 fork 回到整页复制。切换开关后要先 `make clean`。
3. 在这个实现上模拟 Dirty COW（CVE-2016-5195）漏洞及其修复，并用测试程序复现。

代码改动如下：

| 文件 | 改动 |
|---|---|
| `kern/mm/mmu.h` | 新增 `PTE_COW 0x100`，占用页表项 RSW 软件位的 bit 8 |
| `kern/mm/pmm.c` | `copy_range` 增加 `share = 1` 的共享分支 |
| `kern/mm/vmm.c` | `dup_mmap` 中 `share = COW_ENABLED` |
| `kern/mm/cow.c`、`cow.h`（新增） | `cow_copy_page`、`do_pgfault`、Dirty COW 模拟 `cow_force_write`、系统调用实现 `do_cowctl` |
| `kern/trap/trap.c` | 写缺页（`CAUSE_STORE_PAGE_FAULT`）先交给 `do_pgfault` |
| `libs/unistd.h`、`libs/cowctl.h`（新增）、`kern/syscall/syscall.c`、用户库 | 新增系统调用 `SYS_cowctl = 32`，用于观察页表项和模拟强制写 |
| `user/cowtest.c`、`user/dirtycow.c`（新增） | 测试程序 |

### 页的标记：PTE_COW 与引用计数

一个用户页处于什么状态，由两样东西决定：

- **页表项的标志位。** `PTE_W` 表示可写；新增的 `PTE_COW` 表示“这是写时复制的共享页，写入时要复制”。RISC-V Sv39 页表项的 bit 8、9（RSW）是留给软件的，硬件不解释，所以 `PTE_COW` 不会影响地址翻译。COW 页的 `PTE_W` 一定是 0，硬件才会在写入时产生 store page fault，内核才有机会复制。
- **物理页的引用计数 `page_ref`。** 框架的 `page_insert` 会给新映射的页加 1，`page_remove` 和进程退出时的 `unmap_range` 会减 1、减到 0 释放。所以引用计数就是“有几个页表项映射着这一页”，不需要另加计数器。

只读页（程序代码、只读数据）本来就不能写，fork 时直接只读共享，不加 `PTE_COW`。这样写缺页处理就能区分两种情况：带 `PTE_COW` 的写是合法的，要复制；不带的写是程序错误，仍然杀掉进程。

### fork：copy_range 的共享分支

`dup_mmap` 对每个 vma 调用 `copy_range(to, from, start, end, share)`，COW 开启时 `share = 1`。对父进程的每个有效页表项：

| 父进程页表项 | 处理 |
|---|---|
| 带 `PTE_W`，或者已经带 `PTE_COW`（父进程自己也是 fork 出来的、这一页还没写过） | 父进程页表项改成 `(perm & ~PTE_W) \| PTE_COW`，`tlb_invalidate(from, start)`；子进程用同样的权限 `page_insert` 同一物理页 |
| 只读（不带 `PTE_W`、`PTE_COW`） | 子进程以原权限 `page_insert` 同一物理页 |

不论哪种情况都不分配数据页，`page_insert` 使物理页引用计数加 1。父进程的页表项被改成只读，所以必须刷新 TLB 中的旧翻译，否则父进程还能沿用缓存中可写的翻译直接写，子进程就会看到父进程的修改。fork 在父进程的上下文中执行，`from` 正是当前使用的页表，`sfence.vma` 刷新的就是它的翻译。

fork 仍要分配的只有子进程的内核栈、PCB、mm 结构和页表。cowtest 开头 fork 一个立即退出的子进程，比较 fork 前后的空闲页数：`COW=0` 时用掉 16 页，`COW=1` 时用掉 8 页（子进程的页目录与各级页表、内核栈等，另外父进程从 fork 返回后写栈也会触发复制）。用户程序越大，节省越多。

### 写缺页：do_pgfault 与 cow_copy_page

任何一方写 COW 页，CPU 都会产生 store page fault（`scause = 15`，`stval` 为出错的虚拟地址）。`exception_handler` 把 `CAUSE_STORE_PAGE_FAULT` 从原来的“访存错误”分支中拆出来，先交给 `do_pgfault`：

```c
case CAUSE_STORE_PAGE_FAULT:
    if (current != NULL && current->mm != NULL && do_pgfault(current->mm, tf->cause, tf->tval) == 0)
    {
        return;
    }
    /* fall through */
```

处理成功必须直接 `return`。`exception_handler` 末尾的通用代码会把 `epc` 加 2 或 4 跳过出错指令，而缺页处理完之后应当重新执行这条写指令。处理失败（返回非 0）时落入原来的分支：用户态杀进程，内核态 panic，所以 testbss 越界写之类的错误照旧被杀。

`do_pgfault` 只接受一种情况：`addr` 在某个 `VM_WRITE` 的 vma 中，页表项有效且带 `PTE_COW`。它调用 `cow_copy_page(pgdir, la, (*ptep & PTE_USER) | PTE_W)`，新的权限加上 `PTE_W`，并且不含 `PTE_COW`。`cow_copy_page` 按物理页的引用计数分两种情况：

| 引用计数 | 处理 |
|---|---|
| 大于 1：还有别人在用这一页 | `alloc_page` 一个新页，`memcpy` 整页，`page_insert` 映射到同一虚拟地址。`page_insert` 发现原来映射的是另一页，会 `page_remove` 旧映射，旧页引用计数减 1 |
| 等于 1：其他共享者已经各自复制走或退出 | 直接改写页表项的权限，复用这一页，不复制 |

第二种情况是 COW 的一个优化：父进程 fork 出的子进程退出后，父进程的页仍带着 `PTE_COW`、引用计数为 1。父进程再写这一页时不必复制，恢复写权限即可。

**内核态也会写到 COW 页。** 内核有时要代替用户进程写用户内存：`do_wait` 把子进程的退出码写进用户传入的 `code_store`，`copy_to_user` 把系统调用的结果写回用户缓冲区。这些写操作在 S 态执行（`sstatus.SUM` 已置位，可以访问用户页），目标页如果仍是 COW 共享页，同样会产生 store page fault，只不过来自内核态。原来的代码对内核态访存错误一律 panic。exit 测例中，父进程 fork 后调用 `waitpid(pid, &code)`，`code` 在父进程的栈上，这一页在 fork 后是 COW 页（父进程之后若还没写过它，内核写入时就会缺页）。所以缺页分支不区分特权级，只要求当前进程有用户地址空间，具体地址是否合法由 `do_pgfault` 检查 vma 判断。cowtest 专门用 `COW_CMD_QUERY` 把结果写进一个还没被写过的 COW 页，来验证这条路径。

### COW 状态机

把一个用户页的状态按页表项标志和引用计数划分，可写 vma 中的页在 ①②③ 之间转换，只读 vma 中的页在 ④⑤ 之间转换，如图 5-1 所示。

<p align="center"><img src="../images/T5-cow-fsm.png" width="95%"></p>
<p align="center">图 5-1　COW 下用户页的状态转换</p>

| 当前状态 | 事件 | 新状态 | 内核动作 |
|---|---|---|---|
| ① 私有可写（`W=1, COW=0, ref=1`） | fork | ② | 父子页表项都改为只读 + `PTE_COW`，引用计数 2 |
| ① | 读、写 | ① | 不缺页 |
| ② COW 共享（`W=0, COW=1, ref≥2`） | 读 | ② | 不缺页 |
| ② | fork | ② | 引用计数加 1 |
| ② | 本进程写 | 本进程 → ①；这一物理页引用计数减 1 | 写缺页，`cow_copy_page` 复制新页 |
| ② | 其他共享者复制走或退出，引用计数降到 1 | ③ | 无（状态由引用计数体现） |
| ③ COW 独占（`W=0, COW=1, ref=1`） | 写 | ① | 写缺页，复用原页，恢复 `PTE_W`、清 `PTE_COW` |
| ③ | fork | ② | 引用计数 2 |
| ④ 只读共享（`W=0, COW=0`） | fork | ④ | 引用计数加 1 |
| ④ | 普通写 | — | 访存错误，进程被杀 |
| ④ | 强制写（见 Dirty COW） | ⑤ | 复制出只读、带 `PTE_D` 的私有副本 |
| 任意 | exit / exec | ⑥ | `unmap_range` 引用计数减 1，减到 0 释放 |

### Dirty COW 的原理

Dirty COW 是 Linux 内核 2007 年引入、2016 年修复的竞争条件漏洞。普通用户可以利用它改写自己只有读权限的文件（例如 `/etc/passwd`、setuid 程序），从而提权。

漏洞出在 `get_user_pages` 上。进程写 `/proc/self/mem` 时，内核要代替进程写它的内存，用的是 `get_user_pages(FOLL_WRITE | FOLL_FORCE)`：`FOLL_FORCE` 表示即使映射是只读的也要写（调试器设置断点要用）。对于只读的私有文件映射，正确的语义是写进进程自己的私有副本，不能改到页缓存中的文件页。它的查找循环是：

1. `follow_page_mask(FOLL_WRITE)` 查页表，页表项只读，查找失败；
2. `faultin_page` 以写方式处理缺页，打破 COW，得到一个私有副本。映射本身是只读的，所以副本也是只读的（但置了 dirty）；
3. 再用 `FOLL_WRITE` 查找仍然会失败，为了不死循环，旧代码在 `faultin_page` 之后把 `FOLL_WRITE` 去掉，意思是“COW 已经做过了，按只读查找就行”，回到 1；
4. 如果在 2 和重新查找之间，同一进程的另一个线程执行 `madvise(MADV_DONTNEED)` 丢掉了这个私有副本，重新查找时缺页处理映射回来的是页缓存中的原始文件页。查找已经不要求可写，于是成功，内核把数据写进了原始文件页。

攻击者用两个线程反复执行“写 `/proc/self/mem`”和“`madvise`”，总有一次会落进这个时间窗口。

修复（Linux 提交 `19be0eaffa3a`）不再去掉 `FOLL_WRITE`，而是加一个 `FOLL_COW` 标志，表示“已经打破过 COW”。查找时，只读页表项只有在“`FOLL_COW` 且页表项 dirty”时才算可写（`can_follow_write_pte`），也就是只接受打破 COW 后得到的私有副本。竞争把页表项换回原始页后，原始页没有 dirty 位，查找失败，再次 `faultin_page` 得到新的私有副本，写入只会落在私有副本上。

### 在 ucore 中模拟

ucore 没有文件系统和页缓存，也没有同一地址空间的多线程，所以按下面的对应关系模拟：

| Linux | ucore 中的模拟 |
|---|---|
| 页缓存中只读文件的页 | fork 后父子只读共享的 `.rodata` 页（状态 ④）。子进程无论如何都不应改动父进程看到的内容 |
| 写 `/proc/self/mem`：`get_user_pages(FOLL_WRITE \| FOLL_FORCE)` | `cowctl(COW_CMD_FORCE_WRITE, addr, val, flags)`，内核函数 `cow_force_write` |
| 另一个线程的 `madvise(MADV_DONTNEED)` 及随后的缺页 | `COW_FW_RACE`：在打破 COW 与重新查找之间确定性地执行一次 `cow_race_zap`，丢掉私有副本，页表项恢复为原始页和原权限 |
| 旧代码去掉 `FOLL_WRITE` / 修复后的 `FOLL_COW` + dirty | `COW_FW_BUGGY` 选择漏洞逻辑，否则用修复逻辑 |

真实漏洞要靠两个线程反复竞争才能碰上时间窗口。这里把竞争固定插在窗口里，每次运行的结果都相同，便于观察和测试。两种逻辑的执行过程如图 5-2 所示。

<p align="center"><img src="../images/T5-dirty-cow.png" width="95%"></p>
<p align="center">图 5-2　Dirty COW 的漏洞路径与修复路径</p>

`cow_force_write` 的循环与 Linux 的 `get_user_pages` 对应：

```c
for (int round = 0; ; round++) {
    // follow_page：重新查找页表项
    ptep = get_pte(mm->pgdir, la, 0);
    if (!foll_write || cow_can_follow_write(*ptep, foll_cow))
        break;                                   // 找到了可以写的页
    // faultin_page：打破 COW。可写 vma 得到可写私有页；只读 vma 得到只读 + PTE_D 的私有副本
    cow_copy_page(mm->pgdir, la, perm);
    if (buggy) foll_write = 0;                   // 漏洞：之后按只读查找
    else       foll_cow = 1;                     // 修复：只接受带 PTE_D 的私有副本
    if (race && pte2page(*ptep) != orig) {       // 注入一次竞争
        race = 0;
        cow_race_zap(mm->pgdir, la, orig, orig_perm);
    }
}
*(page2kva(pte2page(*ptep)) + offset) = val;     // 经内核直接映射写入，不受页表权限限制
```

（上面省略了错误检查和轮数上限。）`cow_can_follow_write` 对应 Linux 的 `can_follow_write_pte`：页表项可写，或者 `foll_cow` 且带 `PTE_D`、不带 `PTE_COW`。打破 COW 时给只读私有副本置 `PTE_D` 作为“这是私有副本”的标记；原始页一直是只读的，硬件不会给它置 D 位。`cow_race_zap` 用 `page_insert(pgdir, orig, la, orig_perm)` 恢复原始页：原始页仍被父进程映射，引用计数至少为 1，`page_insert` 先给它加 1，再移除私有副本的映射，私有副本的引用计数降为 0，被释放。

三个场景的过程：

- **漏洞逻辑，无竞争：** 打破 COW 后去掉“写”意图，重新查找找到的是私有副本，写进私有副本。所以单有漏洞逻辑并不出错，必须碰上竞争。
- **修复逻辑，有竞争：** 竞争把页表项换回原始页，原始页没有 `PTE_D`，查找失败，再次打破 COW 得到新的私有副本，写进新副本。共三轮。
- **漏洞逻辑，有竞争：** 竞争把页表项换回原始页，查找不再要求可写，直接找到原始页，写进了父子共享的只读页，父进程看到的字符串被改掉。

### 测试与验证

**cowtest** 用 `COW_CMD_QUERY` 读出页表项、物理地址和引用计数，逐个检查状态机中的转换，全部用 `assert` 判断。被测数组用 `__attribute__((aligned(4096)))` 独占一页，避免和其他变量共享一页而受到干扰。

| 检查项 | 对应转换 |
|---|---|
| fork 后子进程与父进程映射同一物理页，只读 + COW，引用计数 2 | ① → ② |
| 子进程查询结果写进另一个尚未写过的 COW 页 `out`，该页随后变为私有可写 | 内核态写缺页，② → ① |
| 子进程写后得到新物理页；父进程的值和物理页不变 | ② → ① |
| 子进程退出后父进程的页仍带 COW、引用计数 1；父进程写后物理页不变 | ② → ③ → ①（复用） |
| 连续 fork 两个子进程，引用计数 3；一个写后另一个仍共享，引用计数 2 | ② 中 fork 与复制 |
| `.rodata` 页 fork 后只读共享、不带 COW；子进程写它被杀，父进程内容不变 | ④ 及普通写 |

第五项中两个子进程的先后顺序不能靠固定次数的 `yield` 保证，所以第一个子进程循环 `yield` 直到引用计数到 3 才写，第二个循环到引用计数离开 3 才检查。运行结果见图 5-3：

<p align="center"><img src="../images/T5-cowtest.png" width="80%"></p>
<p align="center">图 5-3　cowtest 运行结果（COW=1）</p>

**dirtycow** 依次运行三个场景，每个场景 fork 一个子进程做强制写，子进程把自己看到的 `secret[0]` 作为退出码带回，父进程再读自己的 `secret[0]`。结果如图 5-4：前两个场景中父进程看到的仍是 `'u'`；第三个场景中父进程看到 `'X'`，只读页被改写，漏洞复现。

<p align="center"><img src="../images/T5-dirtycow.png" width="90%"></p>
<p align="center">图 5-4　dirtycow 运行结果：只有“漏洞逻辑 + 竞争”改写了共享的只读页</p>

**两种编译开关下的结果（WSL，gcc 15.1.0，QEMU 4.1.1）：**

| 检查 | `COW=1`（默认） | `COW=0` |
|---|---|---|
| `make` | 零警告 | 零警告 |
| `make grade` | 130/130 | — （评测脚本用默认开关） |
| cowtest | 全部检查通过，fork 用 8 页 | 打印 fork 用 16 页后跳过 |
| dirtycow | 场景 C 复现漏洞 | 只读页在 fork 时已被复制，三个场景都不影响父进程 |
| forktree、waitkill（未计分） | 正常结束 | 正常结束 |

### 局限

- 竞争是确定性注入的，没有真正的并发。ucore 的用户进程没有共享地址空间的线程，`do_pgfault` 也就没有加 `lock_mm`；如果以后支持 `CLONE_VM` 的用户线程，缺页处理和 `cow_force_write` 都要在 mm 锁内完成。
- 本实验加载程序时就映射好全部页，没有按需调页，所以 `do_pgfault` 只处理“写 COW 页”这一种缺页。
- `COW_CMD_FORCE_WRITE` 的漏洞逻辑只用于演示，真实内核中不应保留。

### 最终提示词

<!-- include:T5-cow.prompt.md -->

### 实现迭代过程

1. **先定标记和状态。** 实现前先确定用 RSW 位 `PTE_COW` 标记共享页、用已有的 `page_ref` 表示共享程度，并把只读页排除在 COW 之外。这样写缺页处理只需判断“可写 vma + `PTE_COW`”，testbss 等越界写仍按原逻辑被杀，不影响评测。
2. **内核态写缺页。** 设计时检查了内核代替用户写用户内存的位置：exit 测例的父进程 fork 后调用 `waitpid(pid, &code)`，`do_wait` 在内核态写父进程栈上的 `code`，而这一页是 COW 页。原来的代码对内核态访存错误一律 panic，因此缺页分支改为不区分特权级。cowtest 中专门加了一项检查覆盖这条路径（`COW_CMD_QUERY` 写进一个尚未写过的 COW 页）。
3. **缺页处理后不能跳过指令。** `exception_handler` 末尾会让 `epc` 跳过出错指令，COW 缺页处理成功后改为直接 `return`，让写指令重新执行。
4. **cowtest 的三方共享检查依赖调度顺序。** 初稿让第二个子进程 `yield` 三次后检查，假设第一个子进程此时已经写完；时钟抢占下这个假设不成立。改为两个子进程各自按引用计数等待（第一个等引用计数到 3 再写，第二个等它离开 3 再查）。
5. **场景顺序。** dirtycow 的“漏洞逻辑 + 竞争”会真的改坏父子共享的只读页，之后再跑其他场景就看不出区别，所以放在最后，前两个场景用 `assert` 确认原始页没被改。
6. **测试时 waitkill 超时。** 在 COW=1 下用 10 秒超时运行 waitkill，停在 `kill parent ok.`。在 COW=0 下现象相同，说明与 COW 无关：waitkill 的子进程要连续 `yield` 6 次，每次都要等自旋的子进程用完 1 秒的时间片。超时改为 40 秒后两种开关下都输出 `kill child1 ok.`。
7. **对照数据。** 为了量化 COW 的效果，cowtest 开头增加 `fork_cost()`，两种开关下都打印 fork 用掉的页数：16 页对 8 页。
