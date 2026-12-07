# T8 公共章节；Challenge 2：用户程序何时加载
- 负责人：nagilix    DDL：12-05    状态：完成    依赖：测试截图依赖 T1～T4
- 主要文件：report/sections/T8-*, report/images/T8-*

## 要求
- Challenge 2（指导书）：“说明该用户程序是何时被预先加载到内存中的？与我们常用操作系统的加载有何区别，原因是什么？”（线索：Makefile 用 `ld -b binary` 把用户程序链接进内核镜像，`KERNEL_EXECVE` 引用 `_binary_obj___user_*_out_start`）。写成 `report/sections/T8-load.md`。
- 公共章节初稿 `report/sections/T8-common.md`：实验目的（参考指导书「实验目的」）、实验环境（各成员的 AI 工具与模型，向组员确认）、测试与验证（`make qemu` 与 `make grade` 截图，等 T1～T4 完成后拍）、实验总结中「AI 协作开发的经验」。
- 截图按 `report/images/T8-*.png` 命名。

## 当前进度 / 下一步
- 12-01：已核对官网 Lab 5 指导书「实验目的」「扩展练习 Challenge」「实验报告要求」原文，完成 `report/sections/T8-load.md` 初稿与 `report/sections/T8-common.md` 前置骨架（实测截图处设显式 `【待补】` 占位）。
- 12-02：已拉取最新 `lab5`（`51264f8`，含 T1 代码及 T2/T3 代码与报告），完成静态内容全面校准：
  1. `report/sections/T8-load.md`：校准因 `Makefile` 新增 `-fnon-call-exceptions` 与 `proc.c` 补入 T2/T3 实现而偏移的全部源码行号（`Makefile:187-196,250-252,269-270,310-316,347-348,370-377`，`proc.c:431-554,513-525,793-811,825-846,852-861`），修正 `load_icode` 为“一次性映射全部段页与栈顶 4 页、无按需调页”及 `kernel_execve` 经 `ebreak` + `kernel_execve_ret` 完整链路；
  2. `report/sections/T8-common.md`：在实验目的、实验环境（补 `-fnon-call-exceptions`）、评测原理（校准 `Makefile:370-377`）及 AI 协作经验中同步融入 T1-T3 真实实现与调测结论（`kernel_execve_ret`/`dup_mmap` 补齐、gcc 15 除零优化排查、SLOB 缓存 3 页定位）。
- 12-03：拉取最新 `lab5`（`c497f41`，T1-T4 全部合入）完成收尾：
  1. `report/sections/T8-load.md`：对照合入 T4 后的 `code/kern/process/proc.c` 重新校准后移源码行号（`KERNEL_EXECVE`/`KERNEL_EXECVE2`：`923-941`、`kernel_execve`：`955-976`、`user_main`：`982-991`）；
  2. 在统一环境（QEMU 4.1.1 / OpenSBI v0.4，GCC 15.1.0）下实测 `make` 零警告、`make qemu` 正常通过 `exit` 与 `init check memory pass.`、`make grade` 13 项全过 **130/130**；
  3. 生成并视觉核验 `report/images/T8-qemu-run.png`（911x1668）与 `report/images/T8-make-grade.png`（921x1182），替换 `report/sections/T8-common.md` 全部 `【待补】` 占位并补充 T1 `sys_pgdir` 只读遍历与 T4 链表不变量自查等 AI 协作经验。
- 12-03（晚）：拉取最新 `lab5`（`77516d4`，含 T0 注释补充与 T5 Challenge 1 COW 合入）完成第三轮同步校准：
  1. `report/sections/T8-load.md`：全量校准偏移后的源码行号（`Makefile:95,193-202,256-258,275-276,316-322,353-354`，`proc.c:450-593,552-555,991-1003,1017-1045,1051-1059`，`elf.h:9-47`）并更新用户测试程序列举；
  2. `report/sections/T8-common.md`：在实验环境中补充 `COW ?= 1` 默认开关说明，校准 `Makefile:376-383` 与 `proc.c:870` 行号；
  3. 在统一 QEMU 4.1.1 环境（`COW=1`）下重新实测 `make` 零警告、`make qemu`（镜像 743KB，`proc.c:870` 处预期 `initproc exit.`）与 `make grade` **130/130**，刷新并视觉核验 `report/images/T8-qemu-run.png`（939x1544）。
- 下一步：T8 全部交付物已完成并核验，待 openfar（T9）合并进 `report/report.md`。

## 关键决策与结论
- **Challenge 2 结论要点**：用户程序在构建期先按 `tools/user.ld`（`0x800020`）链成独立 ELF `obj/__user_<prog>.out`，再由 `Makefile:248` 的 `ld --format=binary` 作为原始字节流封装进内核 `.data` 段（受 `--gc-sections` 与 `-DTESTSTART` 控制裁剪），最终在 **QEMU 启动复位期**由 `-device loader` 随 `bin/ucore.img` 一次性预先载入物理内存 `0x80200000`（`page_init` 将 `end` 之前标为 `PG_reserved` 常驻保留），运行期 `load_icode` 仅做内存到内存拷贝，以此在尚未实现磁盘驱动、文件系统（Lab 8）与按需调页的阶段聚焦进程管理核心闭环。
- **评测分值核对结论**：逐行核查 `code/tools/grade.sh:320-443` 确认，尽管脚本中间遗留了 `pts=10`、`pts=15` 赋值，但全部 13 个 `run_test` 均调用 `-check default_check`，函数内部固定设置 `pts=7`（`check result`）与 `pts=3`（`check output`），故单项均为 10 分，满分 **130/130**。
- **环境表说明**：本人登记为 `Antigravity（终端 Agent）` + `Gemini 4 Carbon / Gemini 4 Neon`；张远、李云鹏沿用 Lab 4 工具与模型登记，若后续有变可在集成前同步更新。

## 验证结果
- 12-03（晚）T5 COW 同步后最终验证（基线 `77516d4`）：
  - 源码行号对照 `77516d4` 全部核实无误（`proc.c:450-593,552-555,870,991-1003,1017-1045,1051-1059`，`Makefile:82-85,95,193-202,256-258,275-276,316-322,353-354,376-383`，`elf.h:9-47`）；
  - 统一环境（QEMU 4.1.1 / OpenSBI v0.4，`COW=1`）实测：`make` 零警告、`make qemu` 正常通过 `exit` 与 `init check memory pass.`（末尾 `proc.c:870`）、`make grade` 13/13 项 `OK`、总分 **130/130**；
  - 截图视觉核验：刷新后的 `report/images/T8-qemu-run.png`（939x1544）与 `report/images/T8-make-grade.png`（921x1182）清晰无裁切、无本地绝对路径泄漏；Markdown 格式、零波浪号范围与无 `【待补】` 残留自检通过。

## 迭代素材
- `grade.sh` 总分核算排查：初看 `grade.sh:354,401,427` 存在 `pts=10` 与 `pts=15` 分段赋值，进一步追踪 `run_test -> check_result -> default_check` 调用链发现 `default_check` 每次均覆盖为 `pts=7` + `pts=3`（仅当 `.qemu.out` 为空触发前置 `fail` 时才会用到外层 `pts`），确认 13 个用户测例正常通过时总分为 `13 * 10 = 130` 分，避免在报告中误算总分。
- 12-03 `make grade` 实测并发干扰排查：在 WSL2 宿主同时并发跑其他重命令时，`grade.sh` 的 `sleep 1` + GDB 附加与 `touch proc.c` 偶发造成单个测例未及时切入目标程序（123/130）→ 在无并发干扰下单独执行 `make grade` 稳定复现 13 项全过 130/130，且 `make qemu` 捕获需经 PTY（`pty.openpty()`）避免串口缓冲截断。

## 留言
- [openfar 12-07] 12-03 晚提交的学习注释让 proc.c 后半段行号整体偏移（只改注释，代码不变），已同步：T8-common `proc.c:870`→`860`；T8-load `991-1003`→`1000-1012`、`1051-1059`→`1060-1068`、`1017-1045`→`1026-1054`、`450-593`→`441-584`、`552-555`→`543-546`（逐行比对确认引用的代码未变）。`T8-qemu-run.png` 按最终代码重拍（panic 行为 proc.c:860），命令行写法不变，没有原图的彩色高亮。
