# T6 分支任务：双 gdb 观察 ecall 与 sret
- 负责人：lyp    DDL：12-05    状态：完成    依赖：T1（需要能跑通用户程序的系统调用）
- 主要文件：report/sections/T6-*, report/images/T6-*

## 要求
- 指导书「分支任务：gdb 调试系统调用以及返回」：用双 gdb（一个 attach QEMU，一个调试 ucore）观察用户态 `syscall` 中的 `ecall` 和返回用户态前的 `sret` 是如何被 QEMU 处理的，简单阅读涉及的 QEMU 源码并解释关键流程。
- 需要回答：QEMU 的指令翻译（TCG Translation）是什么，lab2 那次双 gdb 调试地址翻译是否也涉及相关内容。
- 记录调试中抓马有趣的细节、从模拟器“用软件模拟硬件”中学到的知识，以及通过大模型解决的问题（情景、思路、交互过程）。
- 指导书示例用户符号为 `obj/__user_exit.out`；本任务选择会调用 getpid 的 hello，实际使用 `add-symbol-file obj/__user_hello.out`。双 gdb 环境可参考 `.claude/tools/dual-gdb.sh` 与 lab2 分支的 `temp/gdb-guide.md`；QEMU 4.1.1 需带调试信息编译。
- 截图放 `report/images/T6-*.png`。交付：`report/sections/T6-gdb-ecall.md`。

## 当前进度 / 下一步
- 2026-12-04：根据 lyp 实际操作对话及两张截图，完成 `report/sections/T6-gdb-ecall.md`；覆盖 ECALL/SRET 源码、getpid 内核处理、TCG 与 Lab2 地址翻译的联系，以及真实调试迭代。
- 最终四段式分析提示词已整理到 `report/sections/T6-gdb-ecall.prompt.md`。保留截图 `T6-priv-change.png`、`T6-sret.png`。
- 本地交付完成，下一步由 openfar 审核并集成 section、提示词和图片；`report.md`、`prompt.md` 本次不编辑。

## 关键决策与结论
- 选择 hello 中的 getpid，避免默认 exit 程序没有 getpid、exit 系统调用不返回的问题；调用号 18 与 ECALL 异常号 8 分开说明。
- 实测闭环：ecall `0x8000a0` → priv `0→1`、scause `8`、sepc `0x8000a0`、入口 PC `0xffffffffc0200f14` → sret `0xffffffffc0200fda` → priv `0`、retpc/用户 PC `0x8000a4`；返回 a0 为 2，与 hello 的 PID 一致。
- 截图没有入口 a0=18 的读数，不把源码常量伪写为截图结果；TCG 翻译阶段来自官方 v4.1.1 源码阅读，运行时断点与其区分。
- QEMU 4.1.1 的 helper_sret 将 SPIE 清零，报告按该版本解释；helper 返回目标与实际客户机 PC 分别验证。
- 本任务仅报告与状态更新；已有 `code/kern/syscall/syscall.c` 未提交注释改动保持原样，不纳入 T6。

## 验证结果
- 人工核对 `report/images/T6-priv-change.png`、`T6-sret.png`，确认上述地址、priv、scause、sepc、retpc 和 a0 与截图一致。
- 对照课程指导书及 QEMU v4.1.1 的 trans_privileged.inc.c、translate.c、op_helper.c、cpu_helper.c 核查处理链；对照仓库 hello、用户库、trap.c、trapentry.S、syscall.c 核查内核链。
- 文档检查通过：UTF-8、代码围栏、两张相对图片链接及 PNG 文件有效（1489×745、1495×805），关键地址与四段式提示词完整；本轮 handoff 改动通过 `git diff --check`。未重新运行 make/qemu/grade，不引用此前 130/130 为本轮实测。

## 迭代素材
- 首个断点不明确 → 默认 exit 不调用 getpid、用户符号需单独加载 → 选 hello，加载用户 ELF，从 getpid 跟到 ecall。
- 在 riscv_raise_exception 按 n 到 cpu_exec，误以为已完成进入内核 → 此时仅抛出异常 → 转到 riscv_cpu_do_interrupt，以 priv/CSR/PC 为停止判据。
- 多条 p 命令被解释成同一表达式，出现 `A syntax error in expression` → 改成逐条输入，成功读出状态。
- 返回后显示 syscall(num=2) → 优化调试信息及 a0 的调用号/返回值复用使入口值不可靠 → 用调用入口、源代码与 PID/返回值交叉解释，不补造入口截图。

## 留言
- [openfar 12-07] 审核通过，两张截图与文字对应。小改：两处图题“图：……”改为统一格式 `<p align="center">图 6-1　……</p>`（合并脚本靠这个格式统一编号），图片改为居中的 `<img>`。已合并进 report.md。
