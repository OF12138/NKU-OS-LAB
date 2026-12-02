# 三、实验整体逻辑分析

## 2.1 本章节的逻辑主线

**Lab 5 的核心任务**是在 Lab 4 纯内核线程调度框架的基础上，跨越 S 态与 U 态的特权级边界，构建具备独立虚拟地址空间与完整生命周期的**用户进程管理体系**。整章围绕四条紧密咬合的问题主线展开：**用户态程序如何受控获取内核服务**、**系统如何从内核态启动第一个用户进程**、**已有用户进程如何派生出独立子进程**，以及**进程如何安全退出并彻底回收全部内核与用户资源**。

从控制流与数据流闭环来看，用户程序运行在受限的 U 态与低半区虚拟地址空间（合法用户访问区间 `USERBASE`-`USERTOP`，即 `0x00200000`-`0x80000000`，程序代码段起始于 `0x00800020`），通过 `ecall` 系统调用、硬件异常或时钟中断陷入 S 态内核；内核依托 `sscratch` 切换至进程专属内核栈，完成系统调用分发、ELF 映像装载、VMA/页表复制或僵尸态状态流转后，再在异常返回点统一检查退出与重调度标志，最终经 `RESTORE_ALL` 与 `sret` 将执行权与返回值交还用户态。

![Lab 5 用户进程启动、系统调用与生命周期闭环流程](../images/T7-lifecycle-flow.png)

<p align="center">图 T7-1　Lab5 用户进程启动、系统调用与生命周期闭环流程</p>

## 2.2 功能的逐步实现

本实验严格按照“先建通信桥梁、再造首个火种、继而支持繁衍、最后闭环回收”的工程依赖顺序分四步推进：

1. **首先扩充双向异常返回底座并建立用户态系统调用通道（T0 基础 + 功能模块一）**。在引入用户进程前必须先打通系统调用，是因为 U 态程序受硬件特权级与页表 `PTE_U` 位严格限制，既不能执行特权指令，也不能直接操作物理内存或调用 `sbi_console_putchar()` 打印字符；若无系统调用接口，用户程序一旦启动便沦为无法输出、无法退出的“黑盒”。为此，`trapentry.S` 先将 `SAVE_ALL` 与 `RESTORE_ALL` 升级为基于 `sscratch` 的双栈切换机制（U 态运行时 `sscratch` 保存内核栈顶，陷入 S 态后清零防嵌套换栈）；在此之上，功能模块一在 `exception_handler()` 中捕获 `CAUSE_USER_ECALL`，先将 `tf->epc` 前移 4 字节（防止返回后重复执行 `ecall`，也避免被 `sys_exec` 改写后的 `epc` 再被误加 4），再转交 `syscall()` 从 `current->tf` 提取 `a0`（调用号）与 `a1`-`a5`（参数），对稀疏分发表 `syscalls[]` 执行范围与非空检查（非法编号返回 `-E_INVAL` 而非 `panic`），分发至各 `sys_*` 处理函数并把结果写回 `tf->gpr.a0`（用户指针校验则在 `do_execve`、`do_wait` 内通过 `user_mem_check()` 完成）；同时，`exception_handler()` 还识别内核态 `a7 == 10` 的 `CAUSE_BREAKPOINT` 供首进程装载复用，并对用户态访存错误或非法指令通过 `kill_user_on_fault()` 调用 `do_exit(-E_KILLED)` 终止出错进程，隔离内核安全边界。
2. **接着打通从内核线程过渡到第一个用户进程的装载与降权链路（功能模块二）**。有了系统调用与异常返回机制后，紧接着要解决“内核初始化后一直处于 S 态，如何第一次进入 U 态执行用户代码”的引导难题。系统在 `proc_init()` 创建 `idleproc`（PID 0）与 `initproc`（PID 1）后，由 `init_main()` 继续派生过渡内核线程 `user_main()`（PID 2，`kernel_thread` 传入 `CLONE_VM`）并循环调用 `do_wait(0, NULL)` 阻塞等待全部用户进程退出回收。`user_main()` 借助 `KERNEL_EXECVE` 宏定位预链接在内核 `.data` 段中的用户 ELF 镜像，调用 `kernel_execve()`：由于 S 态执行 `ecall` 会陷入 M 态 OpenSBI，无法进入内核 trap 入口，故 `kernel_execve()` 将 `a0 = SYS_exec`、`a1`-`a4`（64 位参数用 `ld` 读取）及约定暗号 `a7 = 10` 装入寄存器，在 `.option norvc` 下执行 4 字节 `ebreak` 人为触发内核态 trap；`exception_handler()` 捕获后将 `epc += 4` 并调用 `syscall() -> sys_exec -> do_execve() -> load_icode()`，新建 `mm_struct` 与独立根页表，逐段解析 `ELF_PT_LOAD` 登记 VMA 并**一次性分配映射所有段物理页**（新页整页清零再拷贝文件内容，`.bss` 自然清零，**不做按需调页**），登记 1 MiB 用户栈 VMA `[USTACKTOP - USTACKSIZE, USTACKTOP)` 并**预先映射栈顶 4 页**，随后切换 `satp` 并将 `trapframe` 改写为 `epc = elf->e_entry`、`gpr.sp = USTACKTOP`、`status` 清零 `SSTATUS_SPP`/`SSTATUS_SIE` 且置位 `SSTATUS_SPIE`；最后由本组在 `trapentry.S` 中补齐的汇编函数 `kernel_execve_ret(tf, current->kstack + KSTACKSIZE)` 将位于内核栈中部的 `trapframe` 从高地址向低地址（防重叠）整体搬移至本进程内核栈最顶端，抛弃不再返回的旧内核栈帧，并跳转至 `__trapret`，借 `RESTORE_ALL` 检测到 `SPP = 0` 写入 `sscratch = kstacktop` 后执行 `sret`，完成首次从 S 态到 U 态的跃迁。
3. **然后实现用户进程的完整复制与进程树挂载（功能模块三）**。单个用户进程成功运行后，操作系统需要具备从父进程派生并发子进程的能力。Lab 4 的 `do_fork()` 只服务于共享内核空间的内核线程（`copy_mm()` 为空操作），功能模块三在此基础上补齐了用户地址空间的深拷贝链路：`copy_mm()` 创建子进程专属 `mm_struct` 并通过 `setup_pgdir()` 建立新页表（同时拷贝 `boot_pgdir_va` 的高半区内核映射，使子进程陷入内核时仍能访问内核空间），随后调用 `dup_mmap() -> copy_range()` 按父进程的 `vma_struct` 链表逐段分配新物理页、复制页内数据并建立同权限 PTE 映射（在 Challenge 1 的 COW 扩展中则改为共享只读页并延迟至写缺页时复制）。配合 `copy_thread()` 将子进程 `tf->gpr.a0` 设为 `0`、`set_links()` 原子维护进程链表与父子兄弟关系（`cptr`/`yptr`/`optr`）及 `wakeup_proc()` 置位可运行态，实现了“父进程返回子 PID、子进程经 `forkret` 返回 0”的标准 `fork` 语义。
4. **最后完善进程退出、父子同步回收与时间片抢占控制（功能模块四 + `do_wait` 协同）**。进程生命周期的最后一环是资源清理与异常控制。由于进程执行退出代码时仍运行在自己的内核栈上且依赖自身 PCB 参与最后一次调度切换，无法“自己释放自己”，故必须拆分为 `do_exit()` 与父进程 `do_wait()` 两阶段配合：`do_exit()` 先调用 `exit_mmap()`、`put_pgdir()`、`mm_destroy()` 彻底归还用户虚拟地址空间与页表物理页，把当前进程残存的子进程全部过继给 `initproc` 防止产生失管孤儿分支，随后将自身状态置为 `PROC_ZOMBIE`、写入 `exit_code`、唤醒处于 `WT_CHILD` 等待态的父进程并调用 `schedule()` 永久让出 CPU；被唤醒的父进程在 `do_wait()` 中完成摘除哈希表与进程树链接（`unhash_proc`、`remove_links`）、释放子进程内核栈（`put_kstack`）与销毁 PCB（`kfree`）的最终收尾。与此同时，`do_yield()` 支持主动让出 CPU，`do_kill()` 通过置位 `PF_EXITING`（必要时唤醒可中断睡眠进程）触发目标进程在返回用户态前退出，而 `interrupt_handler()` 每 `TICK_NUM` 次时钟中断置位 `current->need_resched` 并在 `trap()` 返回 U 态前调用 `schedule()`，使死循环用户程序也能被公平抢占，从而完整闭合了用户进程的创建、执行、并发、抢占与消亡全链路。
