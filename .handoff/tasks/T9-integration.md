# T9 集成
- 负责人：openfar    DDL：12-06    状态：进行中    依赖：T1～T8
- 主要文件：report/report.md, report/prompt.md

## 要求
- 审核各成员提交；按模板把 sections 合并进 `report/report.md`（`merge-report.py` 的 `init()` 按 lab5 章节调整），提示词汇总进 `report/prompt.md`。
- 最终 `make qemu` 与 `make grade` 验证。

## 当前进度 / 下一步
- 12-03：`merge-report.py --init 2026-12-03` 生成 report.md（9 张图）和 prompt.md（T1～T5 共 5 个提示词文件）。T6 尚未交付，报告中「分支任务」处是【待补】占位。
- 下一步：T6 提交后运行 `python .claude/tools/merge-report.py --fill`（先 `git status` 确认 report.md 没有未提交修改），T6 的截图图号会自动重排；提交后把 T9 标为完成。

## 关键决策与结论
- 章节顺序：一、二、五（T8-common）、三（T7-logic）、四：功能模块一～四（T1～T4）→ 分支任务（T6）→ Challenge 1（T5）→ Challenge 2（T8-load）；六：对操作系统的理解（T7-knowledge）+ AI 协作开发的经验（T8-common）。prompt.md 顺序 T1～T4、T6、T5。
- 从此以后 report.md 由人工修改；成员再改 section 时用 `--replace`，不要 `--init --force`。

## 验证结果
- 12-03 当前 HEAD（含 T5 COW，默认开启）：`make` 零警告，`make qemu` 输出 `exit pass.`、`all user-mode processes have quit.`、`init check memory pass.`；`make grade` 130/130。

## 迭代素材

## 留言
- [lyp 2026-12-04] T6 已在本地完成：`report/sections/T6-gdb-ecall.md`、`T6-gdb-ecall.prompt.md` 及两张 `T6-*.png`，请审核后用现有 `--fill` 流程集成。正文区分截图实测与源码分析，未修改内核、report.md、prompt.md。
