# 一、实验目的

结合 Lab 5（用户进程管理）实验指导书与核心内核模块设计，本实验的主要目的是：

1. **了解第一个用户进程的创建与首次进入用户态的完整过程**：
   - 理解系统如何从纯内核态运行的 `idleproc`（PID 0）与 `initproc`（PID 1）出发，创建过渡内核线程 `user_main`，并通过 `KERNEL_EXECVE -> kernel_execve() -> do_execve() -> load_icode()` 解析内存中的 ELF 可执行映像；
   - 掌握新进程独立虚拟地址空间（`mm_struct`、`vma_struct`、用户页目录表及用户栈）的建立方式，以及构造用户态 `trapframe`（设置用户入口 `epc`、用户栈顶 `sp`、清除 `SSTATUS_SPP` 并置位 `SSTATUS_SPIE`）后复用 `__trapret` 与 `sret` 首次切入 U 态的底层机理。

2. **了解系统调用（System Call）框架的实现机制**：
   - 掌握用户态标准库（`user/libs/ulib.c`、`user/libs/syscall.c`）将 `a0`（系统调用号）与 `a1`-`a5`（参数）装入寄存器并执行 `ecall` 陷入 S 态内核的调用约定；
   - 深入理解 `trapentry.S` 中 `SAVE_ALL` 与 `RESTORE_ALL` 借助 `sscratch` 寄存器完成用户栈与内核栈双向切换的硬件协作机制，以及 `exception_handler() -> syscall() -> sys_*()` 完成 `epc` 前移、系统调用号边界检查、`user_mem_check()` 用户指针校验与返回值写回的完整闭环。

3. **了解 ucore 如何实现 `sys_fork` / `sys_exec` / `sys_exit` / `sys_wait` 等核心系统调用以管理进程生命周期**：
   - 掌握 `do_fork() -> copy_mm() -> dup_mmap() -> copy_range()` 按 VMA 与物理页粒度复制父进程地址空间（及进阶写时复制 COW 机制）的实现过程；
   - 掌握 `do_exit()` 释放用户内存并转入 `PROC_ZOMBIE`、孤儿进程向 `initproc` 托孤、`do_wait()` 睡眠等待与回收子进程内核栈/PCB，以及 `do_yield()`、`do_kill()` 与周期性时钟中断置位 `need_resched` 实现抢占式轮转调度的协同状态机。

4. **深化契约驱动的多 Agent 协同操作系统研发能力**：
   - 延续“四段式提示词契约 + `.handoff/` 异步任务看板 + 临时目录注入评测”的团队工程规范，在多模块强耦合场景下保障代码质量、接口一致性与文档可追溯性。

---

# 二、实验环境

## 软件与运行环境

本实验全组继续统一使用 **QEMU 4.1.1**（内置 OpenSBI v0.4），保持 `-device loader,file=bin/ucore.img,addr=0x80200000` 加载行为与前期实验完全一致。物理内存管理器按评测输出要求填回 Lab 2 的 First-Fit 实现（`default_pmm_manager`）；同时在 `code/Makefile` 中保留 gcc 14 及以上版本的 `-Wno-error=int-conversion -Wno-error=incompatible-pointer-types` 兼容项，对评测注入目录单独关闭 `-Wno-incompatible-pointer-types`，并对用户程序目录追加 `-Wno-array-bounds` 以兼容 `user/testbss.c` 的越界访存测试。

| 成员 | 宿主系统 | QEMU 版本 | 交叉编译工具链 | 调试器版本 |
| :--- | :--- | :--- | :--- | :--- |
| 2411264-张远 | WSL2 Ubuntu 24.04 | 4.1.1（OpenSBI v0.4） | riscv64-unknown-elf-gcc 15.1.0 | riscv64-unknown-elf-gdb 16.3 |
| 2414099-李云鹏 | WSL2 Ubuntu 22.04 | 4.1.1（OpenSBI v0.4） | SiFive riscv64-unknown-elf-gcc 10.2.0 | riscv64-unknown-elf-gdb 10.1 |
| 2413074-刘昀皓 | WSL2 Ubuntu 24.04 | 4.1.1（OpenSBI v0.4） | riscv64-unknown-elf-gcc 15.1.0 | riscv64-unknown-elf-gdb 16.3 |

全组成员在本地执行编译与评测时均显式指定 `QEMU=$HOME/Environment/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64`，确保 `make qemu` 与 `make grade` 调用同一模拟器二进制。

## AI 工具与底层模型

全组采用异构终端 Agent 分工协作模式，各成员在本实验中的职责与模型配置如下：

| 成员 | 负责任务 | AI 编程工具 | 底层模型 | 备注 / 特殊配置 |
| :--- | :--- | :--- | :--- | :--- |
| 2411264-张远 | T0, T2, T3, T5, T9 | Claude Code（终端 Agent） | Claude Opus 5.5 | 环境集成、首个用户进程、进程复制、COW 与报告集成 |
| 2414099-李云鹏 | T1, T4, T6 | Codex（终端 Agent） | gpt-6.1-sol | 系统调用分发、进程退出与控制、双 GDB 观察 `ecall`/`sret` |
| 2413074-刘昀皓 | T7, T8 | Antigravity（终端 Agent） | Gemini 4 Carbon | 整体逻辑分析与原理对照、Challenge 2 剖析、公共章节与测试验证 |

---

# 五、测试与验证

### 1. 测试设计与评测原理

Lab 5 的自动化评测由 `code/Makefile:366-374`、`code/tools/inject.py`、`code/tools/test_lab5.c` 与 `code/tools/grade.sh` 联合构成，采用“内核白盒断言注入 + 13 组用户态黑盒程序端到端验证”的双重检查机制：

1. **隔离拷贝与内核钩子注入（`code/tools/inject.py:149-168`）**：执行 `make grade` 时，构建脚本先将工作区源码复制到临时目录 `/tmp/lab5_grade`，由 `inject.py` 将 `test_lab5.c` 和 `test_lab5.h` 放入 `kern/test/`，并在不破坏原有逻辑的前提下向 `kern/process/proc.c` 注入三项内核级单元测试：
   - 在 `proc_init()` 末尾注入 `test_lab5_process_create()`：校验 `idleproc`（PID 0）与 `initproc`（PID 1）的状态、父子指针与初始上下文，输出 `[Test Process Create] PASS`；
   - 在 `init_main()` 开头注入 `test_lab5_syscall()`：构造伪造 `trapframe` 直接调用 `exception_handler()`，验证 `CAUSE_USER_ECALL` 下 `SYS_getpid` 返回当前 PID 且 `epc` 从 `0x1000` 前移至 `0x1004`、非法系统调用号 `0` 返回 `-E_INVAL`，输出 `[Test Syscall] PASS`；
   - 在 `init_main()` 开头紧接着注入 `test_lab5_process_control()`：验证 `do_yield()` 返回 `0` 并置位 `current->need_resched`、`do_kill(-1) == -E_INVAL`、`do_wait(-1, NULL) == -E_BAD_PROC`，输出 `[Test Process Control] PASS`。

2. **用户态程序逐项构建与双维度判分（`code/tools/grade.sh:320-443`）**：`grade.sh` 依次通过 `make build-<prog> DEFS+=-DDEBUG_GRADE` 将 `code/user/` 下的 **13 个用户态测试程序**分别编译嵌入内核镜像，在 QEMU 中运行并在抵达内核监控器 `readline` 断点时捕获串口日志。每个测例均通过 `default_check` 执行两部分检查（单项 `7 + 3 = 10` 分，13 项满分共 **130/130**）：
   - **测例专属行为检查（`check result`，7 分）**：使用固定串或正则表达式匹配该用户程序的预期输出，并断言未出现 `user panic at .*` 等异常输出（涵盖异常保护类 `badsegment`、`divzero`、`softint`、`faultread`、`faultreadkernel`、`badarg`；基础加载与内存类 `hello`、`testbss`、`pgdir`；进程复制、抢占与回收闭环类 `yield`、`exit`、`spin`、`forktest`）；
   - **内核自检与注入断言检查（`check output`，3 分）**：统一验证 `default_pmm_manager`、物理页与多级页表自检、VMA/VMM 自检、时钟中断初始化以及上述三个 `[Test ...] PASS` 标记全部正常输出。

### 2. 测试执行截图

#### （1）日常运行输出（`make qemu`）

```bash
export QEMU=$HOME/Environment/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64
make qemu
```

> **【待补】待 T1-T4 代码全部合入后，在统一 QEMU 4.1.1 环境下实测 `make qemu`（默认加载运行 `exit` 用户程序并完成 `initproc` 回收与内存泄漏检查），补入终端渲染截图 `../images/T8-qemu-run.png` 及结果说明。**

#### （2）自动化评测输出（`make grade`）

```bash
export QEMU=$HOME/Environment/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64
make grade
```

> **【待补】待 T1-T4 代码全部合入后，在统一 QEMU 4.1.1 环境下执行 `make grade` 通过全部 13 个测例（130/130），补入终端渲染截图 `../images/T8-make-grade.png` 及评分核验说明。**

---

# 六、实验总结与收获

## AI 协作开发的经验

在 Lab 5（用户进程管理）跨实验代码迁移面广、模块间状态耦合显著增强的背景下，全组围绕契约化提示词与异步并行工程积累了以下实践经验：

### 1. 基于三方基线比对精准迁移跨实验代码，识别隐性语义变更
本实验同时依赖 Lab 2、Lab 3 与 Lab 4 的核心实现，但框架代码并非简单叠加，而是存在多处接口与测试契约的微妙调整。在 T0 框架整合阶段，通过对比旧实验基线与 Lab 5 新框架，提前排除了三类典型的“直接照搬即翻车”陷阱：
- **物理内存管理器契约回归**：Lab 4 框架的 `default_pmm.c` 实际对应 Best-Fit，而 Lab 5 框架的 `default_check` 与 `grade.sh` 明确要求 `memory management: default_pmm_manager`（First-Fit），且头文件以 `extern` 暴露了 `free_area`，通过精准切回 Lab 2 的 First-Fit 实现消除了自检与评分不匹配风险；
- **时钟中断从“定时关机”转向“时间片抢占”**：Lab 3 的时钟中断在打印 10 次后调用 `sbi_shutdown()`，且 `print_ticks()` 在 `-DDEBUG_GRADE` 下会直接触发 `panic` 中断评测，T0 将其重构为每 `TICK_NUM`（100）次时钟中断置位 `current->need_resched = 1`，为 `spin` 等死循环用户进程被父进程抢占回收提供了底层保障；
- **异常返回宏 `RESTORE_ALL` 双向适配**：在进入功能模块开发前先行完成 `trapentry.S` 中 `sscratch` 的条件写入（仅当 `SSTATUS_SPP == 0` 即返回 U 态时保存内核栈顶 `sp + 36 * REGBYTES`），为后续 T1 系统调用返回与 T2 首次进入用户态奠定了统一的底层汇编契约。

### 2. 本地临时编译桩隔离跨模块符号依赖，解除串行阻塞
Lab 5 框架自带的 `kern/syscall/syscall.c` 在分发表中直接引用了 `sys_exit` 等 9 个静态函数，在 T1 实现前整个内核无法通过编译；同时 `make grade` 注入的 `test_lab5.c` 同时引用了 T1 的 `exception_handler`、T2 的 `do_wait` 与 T4 的 `do_yield`/`do_kill`。全组延续“主分支严守职责边界、本地副本按需加最小 `STUB` 桩独立编译验证”的协作约定，使各成员在上下游模块尚未合入时即可独立验证自身代码的编译零警告与运行逻辑，避免了在共享分支提交半成品代码。

### 3. 显式对齐跨任务共享状态机契约，防止进程回收死锁
在功能分工上，`do_wait()` 归属 T2（`openfar`），而 `do_exit()` 与 `do_kill()` 归属 T4（`lyp`），二者共享同一套父子兄弟链表（`set_links` / `remove_links`）、等待标志（`wait_state = WT_CHILD`）、退出标记（`PF_EXITING`）与僵尸唤醒协议（`PROC_ZOMBIE` + `wakeup_proc(parent)`）。通过在 `.handoff/tasks/` 任务卡中提前明确 `nr_process` 增减归口于 `set_links`/`remove_links`（避免与 Lab 4 `do_fork` 原有的手动计数重复）以及父进程睡眠唤醒条件，有效防止了异构 Agent 各自生成代码后出现孤儿漏挂或父进程永久睡眠的竞态缺陷。

### 4. 前后端解耦先行完成静态链路剖析，压缩集成尾期窗口
针对分析与公共文档任务（T7 整体逻辑与原理对照、T8 Challenge 2 与公共章节），不等 T1-T4 全部完工再启动，而是先行基于已定型的 `Makefile`、`kernel.ld`、`user.ld`、`trapentry.S`、`inject.py` 与 `grade.sh` 完成二进制预加载机理剖析、评测计分模型拆解及全生命周期流程图绘制，仅将依赖最终代码行号与实机运行输出的环节留至 T1-T4 合入后一次性闭环校准，确保团队在紧凑周期内高质量按时交付。
