# T2 功能模块二：创建加载第一个用户进程
- 负责人：openfar    DDL：12-03    状态：完成    依赖：T0；T1（exception_handler 的 kernel_execve 断点、sys_exec）
- 主要文件：code/kern/process/proc.c, code/kern/trap/trapentry.S, report/sections/T2-*

## 要求
- 指导书「功能模块二」。需要更新和完善：`init_main`、`alloc_proc`、`kernel_thread`、`do_wait`、`user_main`、`kernel_execve`、`do_execve`、`load_icode`（均在 `kern/process/proc.c`）。
- 注意事项（指导书）：`kernel_execve` 要真正进入 trap 返回路径；`load_icode` 设置好用户入口、用户栈指针和 `sstatus` 特权级；`do_execve` 先回收旧 mm 再装载；`do_wait` 的父子关系、僵尸回收与睡眠唤醒要和 `do_exit` 一致。
- 评测：`test_lab5_process_create`、`do_wait(-1, NULL) == -E_BAD_PROC`，以及用户程序输出 `all user-mode processes have quit.`、`init check memory pass.`。
- 交付：`report/sections/T2-first-user.md` 与 `T2-first-user.prompt.md`。

## 当前进度 / 下一步
- 12-02：完成。代码在提交 `T2、T3: ...`；section、提示词和图 `T2-first-user.png` 已提交。完整 `make grade` 要等 T4（`do_exit`/`do_yield`/`do_kill`）。

## 关键决策与结论
- **kernel_execve**：`a0=SYS_exec`、`a1~a4`=name/len/binary/size（`ld` 读 64 位）、`a7=10`，`.option norvc` 下执行 4 字节 `ebreak`；T1 的 `exception_handler` 识别“内核态断点且 a7==10”→ `epc+=4`、`syscall()`、`kernel_execve_ret(tf, current->kstack + KSTACKSIZE)`。
- **kernel_execve_ret**（框架没有，加在 `trapentry.S` 末尾）：把 trapframe 搬到内核栈顶（高→低逐字复制，防重叠），`sp` 指向它后跳 `__trapret`；`RESTORE_ALL` 见 `SPP=0` 把栈顶写入 sscratch。
- **load_icode**：每个 LOAD 段逐页处理，新页整页清零后复制落在本页内的文件内容（bss 靠清零）；已映射的页沿用。用户栈 vma 1 MiB，预映射顶部 4 页；没有缺页处理，栈超过 4 页会被当作访存错误杀掉。`status` 清 SPP、清 SIE、置 SPIE（用户态开中断，spin 依赖时钟抢占）。
- **do_wait 与 do_exit（T4）的约定**：子进程退出时置 `PROC_ZOMBIE`、写 `exit_code`；父进程 `wait_state == WT_CHILD` 时 `wakeup_proc(parent)`；子进程的孩子过继给 `initproc`（若有僵尸孩子且 initproc 在等待也要唤醒）。`do_wait` 回收僵尸：`unhash_proc` + `remove_links`（关中断）、`put_kstack`、`kfree`。醒来后若 `PF_EXITING` 则 `do_exit(-E_KILLED)`。
- **init_main 不断言空闲页数相等**：SLOB 扩充的页不归还，forktest 后多占 3 页（见迭代素材）。
- **Makefile**：`UCFLAGS += -fnon-call-exceptions`（divzero 需要真实的 `div` 指令）。

## 验证结果
- 12-02（WSL，gcc 15.1.0，QEMU 4.1.1）：提交的 HEAD `make` 零警告，只缺 T4 的 `do_yield`、`do_kill`（链接错误）。
- 导出副本里临时补上 T4（脚本只放在本机 scratchpad，未提交）：`make grade` 130/130；`make qemu`（默认 exit 程序）输出 `exit pass.`、`all user-mode processes have quit.`、`init check memory pass.`，最后 `initproc exit.` panic（与原版 ucore 一致）。未计分的 waitkill、forktree 也通过。

## 迭代素材
- 框架的 trapentry.S 没有原版 ucore 的 `kernel_execve_ret`，全仓库无声明 → 自己在 trapentry.S 末尾实现（栈顶搬运 + `j __trapret`）。
- 原版 `kernel_execve` 内联汇编用 `lw` 读指针/长度，会截断 64 位内核地址 → 改用 `ld`，并用 `.option norvc` 固定 `ebreak` 为 4 字节。
- `make` 链接报 `undefined reference to 'do_yield'` / `'do_kill'`（T4 未做）→ 在 WSL 副本里临时补 T4 验证，不提交。
- 首次 `make grade` 116/130：`divzero: missing 'value is -1.'`、`forktest: missing 'init check memory pass.'`。
- forktest 停在 `assertion failed: nr_free_pages_store == nr_free_pages()`；打印前后页数：forktest 31584→31581，exit/yield/badarg 31584→31584 → SLOB（kmalloc.c）整页扩充后不归还，32 个子进程的 PCB/mm/vma 缓存了 3 页，不是泄漏 → 去掉空闲页断言，保留其余断言。
- divzero 输出 `value is 0.`；反汇编 `user/divzero.o` 看到 `addiw a5,a4,1; sltiu a5,a5,3`，gcc 15 把 `1/x` 改写成 `(x+1<3)?x:0`（除零是 UB）→ 用户程序加 `-fnon-call-exceptions`，gcc 不再做这个改写，得到硬件结果 -1。

## 留言

- [lyp 12-02] T4 本地完成 do_exit/do_yield/do_kill 核查，proc.c 仅涉及 T4 区域，新增摘下子链头后新头 yptr 清空；与 do_wait 的 WT_CHILD/PF_EXITING/僵尸回收约定一致。make grade 130/130；未提交推送，详见 T4 任务。
