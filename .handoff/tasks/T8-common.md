# T8 公共章节；Challenge 2：用户程序何时加载
- 负责人：nagilix    DDL：12-05    状态：进行中    依赖：测试截图依赖 T1～T4
- 主要文件：report/sections/T8-*, report/images/T8-*

## 要求
- Challenge 2（指导书）：“说明该用户程序是何时被预先加载到内存中的？与我们常用操作系统的加载有何区别，原因是什么？”（线索：Makefile 用 `ld -b binary` 把用户程序链接进内核镜像，`KERNEL_EXECVE` 引用 `_binary_obj___user_*_out_start`）。写成 `report/sections/T8-load.md`。
- 公共章节初稿 `report/sections/T8-common.md`：实验目的（参考指导书「实验目的」）、实验环境（各成员的 AI 工具与模型，向组员确认）、测试与验证（`make qemu` 与 `make grade` 截图，等 T1～T4 完成后拍）、实验总结中「AI 协作开发的经验」。
- 截图按 `report/images/T8-*.png` 命名。

## 当前进度 / 下一步
- 12-01：已核对官网 Lab 5 指导书「实验目的」「扩展练习 Challenge」「实验报告要求」原文，完成：
  1. `report/sections/T8-load.md`（Challenge 2 完整定稿：梳理编译期 `--format=binary` 封装进内核 `.data` 段、QEMU `-device loader` 上电预载入 `0x80200000`、`load_icode` 内存态二次拷贝三阶段链路，以及与通用 OS 按需分页加载的四维差异与三点原因）；
  2. `report/sections/T8-common.md` 前置骨架（实验目的、实验环境表、测试注入与 130/130 评分机制解析、AI 协作开发经验初稿，实测截图处设显式 `【待补】` 占位）。
- 下一步：待 T1-T4 合入后，校准 `T8-load.md` 中 `proc.c` 的行号，在统一 QEMU 4.1.1 下实测 `make qemu` 与 `make grade`，渲染生成 `report/images/T8-qemu-run.png` 与 `report/images/T8-make-grade.png` 并补齐 `T8-common.md`。

## 关键决策与结论
- **Challenge 2 结论要点**：用户程序在构建期先按 `tools/user.ld`（`0x800020`）链成独立 ELF `obj/__user_<prog>.out`，再由 `Makefile:248` 的 `ld --format=binary` 作为原始字节流封装进内核 `.data` 段（受 `--gc-sections` 与 `-DTESTSTART` 控制裁剪），最终在 **QEMU 启动复位期**由 `-device loader` 随 `bin/ucore.img` 一次性预先载入物理内存 `0x80200000`（`page_init` 将 `end` 之前标为 `PG_reserved` 常驻保留），运行期 `load_icode` 仅做内存到内存拷贝，以此在尚未实现磁盘驱动、文件系统（Lab 8）与按需调页的阶段聚焦进程管理核心闭环。
- **评测分值核对结论**：逐行核查 `code/tools/grade.sh:320-443` 确认，尽管脚本中间遗留了 `pts=10`、`pts=15` 赋值，但全部 13 个 `run_test` 均调用 `-check default_check`，函数内部固定设置 `pts=7`（`check result`）与 `pts=3`（`check output`），故单项均为 10 分，满分 **130/130**。
- **环境表说明**：本人登记为 `Antigravity（终端 Agent）` + `Gemini 4 Carbon`；张远、李云鹏沿用 Lab 4 工具与模型登记，若后续有变可在集成前同步更新。

## 验证结果
- 源码行号逐一对照当前 `lab5`（`5234e10`）核实无误：`Makefile:89,183-194,246-248,265-266,306-312,343-345,366-374`、`tools/kernel.ld:40-58`、`tools/user.ld:4-38`、`kern/init/entry.S:89-109`、`kern/mm/pmm.c:168-184`、`kern/process/proc.c:513-531`、`libs/elf.h:9-46`、`tools/inject.py:149-168`、`tools/grade.sh:320-443`。
- 格式自检：Zero Emoji、禁用 `<center>`、禁用半角波浪号范围、Markdownlint 规范核查全部通过。

## 迭代素材
- `grade.sh` 总分核算排查：初看 `grade.sh:354,401,427` 存在 `pts=10` 与 `pts=15` 分段赋值，进一步追踪 `run_test -> check_result -> default_check` 调用链发现 `default_check` 每次均覆盖为 `pts=7` + `pts=3`（仅当 `.qemu.out` 为空触发前置 `fail` 时才会用到外层 `pts`），确认 13 个用户测例正常通过时总分为 `13 * 10 = 130` 分，避免在报告中误算总分。

## 留言
