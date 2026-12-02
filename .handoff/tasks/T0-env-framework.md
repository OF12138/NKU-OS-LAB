# T0 环境与框架
- 负责人：openfar    DDL：12-01    状态：完成    依赖：无
- 主要文件：code/kern/trap/trapentry.S, code/kern/trap/trap.c, code/kern/mm/pmm.c, code/kern/mm/default_pmm.c, code/kern/process/proc.c, code/kern/process/switch.S, code/kern/schedule/sched.c, code/Makefile

## 要求
- 指导书：“本实验依赖实验2/3/4。请使用你此前设计的提示词生成相应实验代码，并将生成结果填写到本实验代码中标有“lab2”/“lab3”/“lab4”注释的对应位置，确保代码能够正确编译。”
- 指导书：“原来lab3的 RESTORE_ALL 宏，它仅能用于纯内核、无用户态的系统。请在此基础上修改，扩充为支持用户态 / 内核态双向异常返回的完整版上下文恢复宏。”（`kern/trap/trapentry.S:70`、`:77`）
- 标记位置：`default_pmm.c:6`、`pmm.c:90`（lab2）；`trap.c:98`、`trapentry.S:70`、`:77`（lab3）；`pmm.c:324`、`sched.c:26`、`switch.S:3`、`proc.c:85`（lab4）。lab4 中 `alloc_proc`、`copy_thread`、`do_fork`、`kernel_thread`、`proc_init`、`proc_run`、`cpu_idle` 等在 lab5 框架里已被删成标记，需要按标记位置填回，再由 T2～T4 更新。
- 沿用 lab4 对 Makefile 的处理：`make qemu` / `make grade` 使用 QEMU 4.1.1；gcc 14+ 的 `-Wno-error=` 兼容项；评测目录单独关警告（Makefile 中不能出现评测目录的字面路径，否则 inject.py 拒绝注入）。
- 学习注释尽量保留（旧框架原版 → 旧 lab 最终版的改动，叠加到新框架上）。

## 当前进度 / 下一步
- 11-23：框架已导入（提交 `T0: 导入 lab5 框架代码`）。
- 12-01：完成。lab2/lab3/lab4 代码与学习注释已填回，RESTORE_ALL 已扩充，编译零警告，`make qemu` 与 lab4 行为一致。下一步由 T1（syscall.c）解除编译阻塞，再做 T2～T4。

## 关键决策与结论
- **合并方法**：对 lab4 改过的 28 个文件做三方合并（基线 = lab4 框架 `a7043b3`，一方 = lab5 框架，另一方 = lab4 最终版），代码以 lab5 框架为准，学习注释全部带过来；16 个文件有冲突，基本是框架重新排版，逐块处理。
- **proc.c 的放置**：lab5 框架只留了标记，lab4 函数按“lab4 实现 + 其后的 lab5 标记”放回，T2～T4 在原处更新：
  - `alloc_proc`、`proc_run`：`lab4 请补充` 标记处；`alloc_proc` 后面是 `lab5 function2 ... update alloc_proc`。
  - `kernel_thread`：`update kernel_thread` 标记之前。`copy_mm`：`update copy_mm` 标记之前。
  - `copy_thread`、`do_fork`：第一个 `lab5 function3 YOUR CODE` 之前。
  - `do_exit`（lab4 的 panic 占位）：`lab5 function4 YOUR CODE` 之前，T4 替换。
  - `init_main`、`proc_init`、`cpu_idle`：文件末尾 `lab5 function2 YOUR CODE` 之后。
  - lab4 的 `do_fork` 仍是 `list_add` + `nr_process++`，lab5 框架提供了 `set_links`/`remove_links`（会维护 `nr_process` 和父子兄弟指针），T3 改用它们时要去掉重复的计数。
- **RESTORE_ALL（trapentry.S）**：先取出 tf 中的 sstatus；`SPP=0`（要回 U 态）时把“本进程内核栈弹掉 trapframe 后的栈顶”（`sp + 36*REGBYTES`）写入 sscratch，`SPP=1` 时不动（SAVE_ALL 已把 sscratch 清零）。这与 lab5 框架的 SAVE_ALL 配对：`csrrw sp, sscratch, sp` 后非 0 表示来自用户态并已换到内核栈。
- **default_pmm.c 填 First-Fit**：lab5 框架的 `default_check` 按 First-Fit 编写，grade 也检查 `memory management: default_pmm_manager`，所以填的是 lab2 分支的 First-Fit 实现（含 lab2 学习注释），不是 lab4 用的 Best-Fit；`free_area` 去掉 static（lab5 的 default_pmm.h 用 extern 声明了它），管理器结构体放在文件末尾（要引用后面定义的 `default_check`）。
- **时钟中断**：lab3 的“打印 10 次后 sbi_shutdown”改为每 `TICK_NUM` 次给 `current` 置 `need_resched`，不再调用 `print_ticks`（`DEBUG_GRADE` 下它会 panic 结束评测）。
- **其他适配**：`trap.h` 字段 `badvaddr` 在 lab5 框架中改名 `tval`；`struct Page.flags` 改为 `uint64_t`；`get_pte` 第二级用 `pde_t *`；lab5 删除了 `enable_paging()`，lab4 的 `page_init` 注释保留；`wakeup_proc` 用 lab5 框架版本（已是 RUNNABLE 时只警告，并清 `wait_state`）。
- **Makefile**：保留 lab4 的注释、QEMU 4.1.1 评测路径、评测目录单独关警告、去掉 `--print-gc-sections`；新增 `UCFLAGS += -Wno-array-bounds`（user/testbss.c 故意越界访问来测缺页）。
- **T1 完成前的编译验证桩**（只在本地副本使用，不要提交）：在 syscall.c 的 `#include <assert.h>` 后加
  `#define STUB(n) static int n(uint64_t arg[]) { return -1; }` 和 `STUB(sys_exit) STUB(sys_fork) STUB(sys_wait) STUB(sys_exec) STUB(sys_yield) STUB(sys_kill) STUB(sys_getpid) STUB(sys_putc) STUB(sys_pgdir)`。

## 验证结果
- 12-01（WSL，gcc 15.1.0，QEMU 4.1.1，syscall.c 加临时桩）：`make` 零警告零错误。
- `make qemu`：`memory management: default_pmm_manager`，`check_alloc_page`、`check_pgdir`、`check_boot_pgdir`、`check_vma_struct`、`check_vmm` 均通过，输出 `this initproc, pid = 1, name = "init"` 等三行后在 `proc.c` 的 `do_exit` 占位处 panic，与 lab4 一致。
- `make grade`：注入的测例引用 `do_yield`、`do_kill`、`do_wait`，T2、T4 完成前链接不过（导入的框架本身也编译不过，不存在“得分降低”）。

## 迭代素材
- 首次编译 `default_pmm.c:15: warning: 'best_fit_check' used but never defined` → lab4 填的是 Best-Fit 框架，lab5 框架的检查函数改名为 `default_check` 且按 First-Fit 写 → 改填 lab2 的 First-Fit 实现。
- 框架 `syscall.c` 报 `'sys_exit' undeclared here` 等 9 个错误 → 属于 T1 待实现的内容，T0 只在本地副本加桩验证。
- `user/testbss.c:29: warning: array subscript 1049600 is above array bounds` → 测例故意越界，只对用户程序关掉 `-Warray-bounds`。
- lab3 的时钟中断处理会在约 10 秒后 `sbi_shutdown`，且 `DEBUG_GRADE` 下 `print_ticks` 直接 panic → 用户进程需要时钟抢占，改为置 `need_resched`。

## 留言

- [lyp 12-02] T4 本地完成 do_exit/do_yield/do_kill 核查，proc.c 仅涉及 T4 区域，新增摘下子链头后新头 yptr 清空；与 do_wait 的 WT_CHILD/PF_EXITING/僵尸回收约定一致。make grade 130/130；未提交推送，详见 T4 任务。
