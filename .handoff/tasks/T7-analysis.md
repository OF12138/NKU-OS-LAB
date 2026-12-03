# T7 整体逻辑分析；知识点与 OS 原理对应
- 负责人：nagilix    DDL：12-05    状态：完成    依赖：T1～T4（对照最终代码核实）
- 主要文件：report/sections/T7-*

## 要求
- 指导书「实验报告要求」：
  1. 说明对本章节整体逻辑线的理解，即本章节是按照什么顺序、围绕哪些功能逐步实现的（系统调用 → 第一个用户进程 → fork → exit/wait）。流程图画成图片，不要用字符画。
  2. 列出本实验中重要的知识点及对应的 OS 原理知识点，简要说明二者的含义、关系和差异。
  3. 列出 OS 原理中很重要、但在本实验中没有对应上的知识点。
- 交付：`report/sections/T7-logic.md`（整体逻辑，放在报告「三」）与 `report/sections/T7-knowledge.md`（知识点，放在「实验总结」）。

## 当前进度 / 下一步
- 12-01：已拉取官网 Lab 5 指导书核对要求，完成 `report/sections/T7-logic.md` 初稿、`report/sections/T7-knowledge.md` 初稿，并绘制流程图 `report/images/T7-lifecycle-flow.png`。
- 12-02：已拉取最新 `lab5`（`51264f8`，含 T1 代码及 T2/T3 代码与报告），逐行核对 `trapentry.S`、`trap.c`、`syscall.c`、`proc.c` 与 `T2-first-user.md`/`T3-fork-copy.md`，完成文档与流程图同步校准：
  1. 补齐 `kernel_execve` 经 S 态 4 字节 `ebreak`（`a7 = 10`）陷入内核、`exception_handler` 先 `epc += 4` 再分发 `sys_exec`、最后由本组在 `trapentry.S` 中新增补齐的 `kernel_execve_ret` 从高到低搬移 `trapframe` 至内核栈顶并经 `__trapret` 执行 `sret` 首入 U 态的完整链路；
  2. 修正 `load_icode` 内存映射表述：一次性映射全部 `ELF_PT_LOAD` 段页，用户栈登记 1 MiB VMA 并预先映射栈顶 4 页（无按需调页）；
  3. 补充 `syscalls[]` 稀疏表边界与非空校验（非法号返回 `-E_INVAL`）、用户态访存/非法指令经 `kill_user_on_fault` 退出等细节，并重绘 `report/images/T7-lifecycle-flow.png`（2920x1700，同步修正“RISC-V 整数除零不触发异常”细节）。
- 12-03：拉取最新 `lab5`（`c497f41`，含 lyp 合入的 T1 `sys_pgdir` 增强与 T4 `do_exit`/`do_yield`/`do_kill`），逐行对照 `code/kern/process/proc.c:800-920` 与 `code/kern/syscall/syscall.c:84-117` 完成终审校准：修正 `do_exit` 关中断临界区内“先置 `PROC_ZOMBIE`/`exit_code`/`PF_EXITING`、唤醒父进程、再摘头过继子进程（清剩余新头 `yptr`）并按需唤醒 `initproc`”的精确执行顺序，补充 `do_yield` 复用 `trap()` 返回调度点、`do_kill` 拒绝 `idleproc`/`initproc` 及唤醒 `WT_INTERRUPTED` 睡眠进程，以及 `sys_pgdir` 只读 Sv39 多级页表遍历 `print_pgdir_level` 细节。
- 12-03（晚）：拉取最新 `lab5`（`77516d4`，含 openfar 合入的 T5 Challenge 1 Copy on Write 与学习注释），响应张远飞书同步完成 T7 联动更新：在 `T7-logic.md` 的模块一与模块三补齐默认 `COW ?= 1`（`make COW=0` 关闭回退深拷贝）、`PTE_COW`（Sv39 RSW bit 8）+ `page_ref` 共享与独占复用、U/S 态 `CAUSE_STORE_PAGE_FAULT` 交 `do_pgfault() -> cow_copy_page()` 直接返回重执行路径；在 `T7-knowledge.md` 同步系统调用总数（基础 9 个 + `SYS_cowctl = 32` 共 10 个）与 COW/Dirty COW 实现细节；同步重绘 `report/images/T7-lifecycle-flow.png` 补入 COW 共享/写缺页路径并修正框④执行顺序。
- 下一步：T7 全部交付物已完成并核验，待 openfar（T9）合并进 `report/report.md`。

## 关键决策与结论
- **整体逻辑拆解**：围绕指导书四条主线，按“T0 双向异常返回 + 模块一系统调用通道 -> 模块二从内核线程过渡装载首个用户进程 -> 模块三复制用户进程地址空间与进程树关系 -> 模块四 `do_exit`/`do_yield`/`do_kill` 与 `do_wait` 及时间片抢占收尾闭环”展开因果递进说明。
- **流程图设计**：`report/images/T7-lifecycle-flow.png` 以虚线划分 S 态与 U 态特权级边界，上半区按四列展示模块一至模块四及调度/返回路径的控制流交互，下半区展示 U 态受限执行及 `ecall`/中断陷入闭环。
- **原理对照覆盖**：涵盖特权级隔离与 `sscratch` 双栈切换、系统调用陷入与 `user_mem_check` 边界校验、ELF 装载与伪造异常返回首入 U 态、VMA 与独立页表、`fork` 深拷贝与 COW、`exit`/`wait` 僵尸回收与孤儿托孤、时钟抢占 `need_resched` 共 7 项核心对照，以及外存按需分页、完整信号机制、MLFQ/CFS 高级调度、多核阻塞同步、多线程与标准 IPC 共 5 项未覆盖原理点。

## 验证结果
- 12-02 视觉走读核验新版 `report/images/T7-lifecycle-flow.png`（2920x1700）：黑白直角矩形、宋体 + Times New Roman + Consolas 字体、箭头与标签间距留白充足，无重叠裁切，内容与 `T2-first-user.md`/`T3-fork-copy.md` 及 `51264f8` 源码完全一致。
- 12-03 终审核验：`T7-logic.md`、`T7-knowledge.md` 与 `c497f41` 最终源码（T0-T4 全部模块）逐项一致；`T7-lifecycle-flow.png` 经视觉复核准确无误；Zero Emoji、零波浪号范围、无本地绝对路径泄漏自检通过。
- 12-03（晚）T5 COW 同步复核：`T7-logic.md`、`T7-knowledge.md` 与 `77516d4` 源码及 `report/sections/T5-cow.md` 完全对齐；重绘后的 `report/images/T7-lifecycle-flow.png`（2920x1700）经视觉走读确认无重叠裁切、标签留白清晰；Markdown 规范自检通过。

## 迭代素材
- 12-01 流程图首版渲染排查：首版 13.4x8.3 画布下，列 1 与列 2 间距 0.50 英寸导致 `sys_exec`、`sys_fork`、`exit/wait` 标签紧贴矩形边框，且左侧 `S 态（Supervisor 内核态）` 尾括号触碰首入 U 态竖向箭头 → 将画布扩至 14.4x8.3、列间距扩至 0.84-0.86 英寸并将首入 U 态箭头右移后重新渲染解决。
- 12-02 对照 T1-T3 真实实现校准：排查发现初稿将用户栈误写为全量映射 256 页、漏写了 `ebreak(a7=10)` 与 `trapentry.S` 新增的 `kernel_execve_ret` 栈顶搬运，且流程图底部误将 RISC-V 除零归入触发异常的类别 → 全部对照 `proc.c`、`trap.c`、`trapentry.S` 与 `T2-first-user.md` 修正并重绘流程图。
- 12-03 对照 T1/T4 最终合入代码终审：核查发现初稿将 `do_exit` 描述为“先过继子进程再置 `PROC_ZOMBIE`”，而最终实现（`proc.c:830-865`）在统一关中断临界区内先置 `PROC_ZOMBIE`/`exit_code`/`PF_EXITING`、唤醒父进程、再过继子进程并清空新头 `yptr`；同时补齐 `sys_pgdir` 只读 Sv39 遍历细节，已在 `T7-logic.md` 与 `T7-knowledge.md` 同步修正。
- 12-03（晚）对照 T5 COW 合入复核与流程图重绘：同步 T5 后发现旧版 `T7-knowledge.md` 仍写“仅 9 个系统调用”且流程图框④仍为旧顺序、框②/框③未体现 COW，初版重绘时 `getpid / putc / 时钟抢占返回` 标签压住框③下边线 → 同步修正系统调用数（9 + `SYS_cowctl = 32`）与 COW 路径，并将框③底边上收至 `y=6.10`、箭头与标签下移留白后重新渲染验证通过。

## 留言
