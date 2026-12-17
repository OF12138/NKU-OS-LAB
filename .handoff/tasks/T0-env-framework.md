# T0 环境与框架
- 负责人：openfar    DDL：12-17    状态：完成    依赖：无
- 主要文件：code/kern/**, code/Makefile

## 要求
- 指导书：“本实验依赖实验2/3/4/5。请使用你此前设计的提示词生成相应实验代码，并将生成结果填写到本实验代码中标有“lab2”/“lab3”/“lab4”/“lab5”注释的对应位置，确保代码能够正确编译。”
- 导入 labcode 的 lab6.zip（官网 2026-11-17 版）到 `code/`，单独提交一次“导入框架”，便于后续 `git show` 取框架原始代码。
- 沿用 lab5 的做法：三方合并（基线 = lab5 框架，一方 = lab6 框架，另一方 = lab5 最终版），代码以 lab6 框架为准，学习注释带过来。
- 沿用 lab5 对 Makefile 的处理（QEMU 4.1.1 评测路径、gcc 14+ 兼容项、评测目录单独关警告、`UCFLAGS` 兼容项）。lab5 的 COW（T5）是 Challenge，是否带进 lab6 由 T0 决定并写在下面。
- 读出 lab6 评测脚本（`tools/grade.sh` 等）检查哪些输出、用哪个调度类，写进「关键决策与结论」，供 T2、T3、T5、T6 参考。

## 当前进度 / 下一步
- 12-17：完成。框架原样导入在提交 `T0: 导入 lab6 框架代码`（取框架原始代码用 `git show <该提交>:code/...`）；合并结果在 `T0: 三方合并填入 lab2～lab5 代码...`。下一步 T1（`alloc_proc`、`interrupt_handler`），然后 T2/T3 补上 `default_sched_class`、`stride_sched_class` 后才能 `make grade`。

## 关键决策与结论
- **合并方法**：对 lab5 最终版改过的 43 个文件做三方合并（基线 `6377fe4` = lab5 框架）。22 个文件 lab6 框架没动，直接用 lab5 最终版；3 个自动合并；18 个有冲突，逐块处理。5 个 lab5 新增文件（COW 相关）直接带入。
- **proc.c**：lab6 框架把 lab4/lab5 实现的函数（`proc_run`、`kernel_thread`、`copy_mm`、`load_icode`、`do_execve`、`do_wait`、`copy_thread`、`do_fork`、`do_exit`、`do_yield`、`do_kill`、`kernel_execve`、`user_main`、`init_main`、`proc_init`、`cpu_idle`）连同标记全部删掉了，只改了 `alloc_proc` 的标记（`//lab6 function1-1 YOUR CODE update alloc_proc`）并新增 `lab6_set_priority`。所以 proc.c 以 lab5 最终版为底，套上这两处改动。`alloc_proc` 仍是 lab5 版本，T1 在原处补调度字段。
- **schedule()（sched.c）**：lab6 框架只留了 `//lab4 请补充你在lab4中的代码`，但 `wakeup_proc` 已改成“唤醒即 `sched_class_enqueue`”。填回 lab4 那种遍历 `proc_list` 的版本，进程只进队列不出队列，所以按 lab6 调度框架的设计改写成：`current` 仍 RUNNABLE 时入队 → `sched_class_pick_next` → `sched_class_dequeue` → 队空用 idleproc → `proc_run`。lab4 遍历版见 lab5 分支（T2 报告“比较 lab5 与 lab6 中实现不同的函数”可以用它）。
- **trap.c**：lab5 的 `interrupt_handler` 放在 `//lab6 function1-2 YOUR CODE update interrupt_handler` 标记下（仍是 lab5 的“每 `TICK_NUM` 次置 `need_resched`”），T1 改为调用 `sched_class_proc_tick(current)`。`exception_handler` 放在 `//lab5 请补充你在lab5中的代码` 下；`kernel_execve_ret` 沿用 lab5 带 noreturn 的声明。
- **其他框架改动**：`init.c` 中 `dtb_init` 挪到 `cons_init` 之后，新增 `sched_init()`；`clock.c` 的 `timebase` 改为静态初始化 100000，先开 `sie.STIE` 再设第一个时钟事件；`entry.S` 把 `.global boot_hartid` 挪到文件末尾（与 lab5 的声明重复，无影响）；`syscall.c` 新增 `sys_gettime`（返回 `ticks*10`）和 `sys_lab6_set_priority`（调用号 255）；`pmm.c`、`vmm.c`、`trapentry.S` 的标记文字改了，代码放在新标记之下。
- **COW 带入 lab6**：沿用 lab5 最终版（`COW ?= 1`，`make COW=0` 关闭；`SYS_cowctl = 32`；用户程序 cowtest、dirtycow）。它和调度无关，带入可以保持与 lab5 最终内核一致。
- **评测（tools/grade.sh、tools/inject.py）**：inject.py 在 `sched_init()` 末尾注入 `test_lab6_rr_scheduler()` 和 `test_lab6_stride_scheduler()`，并把测例目录加进 `KINCLUDE`/`KSRCDIR`（Makefile 里不能出现该目录名或 `test_lab6.h`，否则拒绝注入）。只跑一次 `-prog priority`，共 60 分：RR Scheduler 10 分、Stride Scheduler 10 分、priority 输出 30 分（`kernel_execve: pid = 2, name = "priority".`、`main: fork ok,now need to wait pids.`、`set priority to 5`～`1`、`all user-mode processes have quit.`、`init check memory pass.`，且不能出现 `user panic`）、启动输出 10 分（`memory management: default_pmm_manager` 等各项 check 和 `++ setup timer interrupts`）。不检查各进程的 acc 比例和 `sched result`。
  - RR 测例：`default_sched_class.name` 必须是 `"RR_scheduler"`；`init` 后 `proc_num == 0`、`max_time_slice == MAX_TIME_SLICE`（init 要自己设，测例传入的是清零的 rq）；对 `time_slice == 0` 的进程 `enqueue` 后 `time_slice == MAX_TIME_SLICE`；`proc_tick` 把 1 减到 0 并置 `need_resched`。
  - Stride 测例：`stride_sched_class.name` 必须是 `"stride_scheduler"`；`init` 后 `lab6_run_pool == NULL`；pick_next 选 stride 最小的并使其 stride 增大；全部 dequeue 后 `lab6_run_pool == NULL`。
  - 两个测例都会被注入，所以 `make grade` 要求两个调度类都存在；`sched_init()` 默认用哪个调度类不影响这两项得分。
- **框架里值得报告的问题**（T7 可写进报告）：
  - 用户态 `user/libs/syscall.c` 的内联汇编从 `ld/sd` 改成了 `lw/sw`，64 位参数只取低 32 位。ucore 的用户地址都在 0x80000000 以下，目前不出错，按框架保留。
  - 框架里多了一个 `kern/process/tools/`（`tools/` 的副本，含 grade.sh、test_lab6.c 等），不参与编译，原样保留。
  - 指导书功能模块一任务三要求分析 `schedule()` 在 lab6 中的变化，但框架没有提供调度类版本的 `schedule()`（见上）。
- **Makefile**：保留 lab5 的注释与评测设置，`PROJ`、`GRADE_TMP` 改为 lab6，注释里的 lab5 测例名改成通用说法。

## 验证结果
- 12-17（WSL，QEMU 4.1.1，提交 `4a13849`）：`make` 除 `undefined reference to 'default_sched_class'`（T2 的内容）外零警告零错误。
- 只在 WSL 副本中把 `default_sched.c` 换成临时 FIFO 桩（不提交）：`make qemu` 打印 `sched class: stub_scheduler`，`exit` 测例通过，`all user-mode processes have quit.`、`init check memory pass.` 后在 `proc.c:859` 的 `initproc exit.` 处 panic，与 lab5 一致。`make build-priority` 后运行：5 个子进程都跑完，`main: wait pids over`。时钟中断还是 lab5 的“每 100 次置 `need_resched`”，各进程分配不均，T1 改完后再看。
- `make grade`：要等 T2、T3 提供 `default_sched_class` 和 `stride_sched_class` 才能链接。

## 迭代素材
- 三方合并后 18 个文件有冲突，大多是 lab6 框架重新排版或改了标记文字，与 lab5 的学习注释冲突 → 逐块保留框架代码与新标记，学习注释放回原处。
- proc.c 冲突 5 处且框架删光了 lab4/lab5 函数 → 放弃逐块合并，改为以 lab5 最终版为底套上框架的两处改动。
- `sched.c` 只有 lab4 标记，填 lab4 的 `schedule()` 会和 `wakeup_proc` 的入队逻辑矛盾 → 改写成调度类版本。
- 首次编译 `sched.c:55: undefined reference to 'default_sched_class'` → 属于 T2 待实现的内容，T0 只在本地副本用桩验证。

## 留言
