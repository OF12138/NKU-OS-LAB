# T7 整体逻辑分析；知识点与 OS 原理对应；公共章节
- 负责人：nagilix    DDL：12-20    状态：完成    依赖：T1～T3（对照最终代码核实）
- 主要文件：report/sections/T7-*

## 要求
- 指导书「实验报告要求」：
  1. 说明对本章节整体逻辑的理解，即本章节是按照什么顺序、围绕哪些功能逐步实现的（调度框架 → RR → 切换到 Stride）。如需流程图，画成图片，不要用字符画。
  2. 列出本实验中重要的知识点及对应的 OS 原理知识点，简要说明二者的含义、关系和差异。
  3. 列出 OS 原理中很重要、但在本实验中没有对应上的知识点。
- 模板公共章节：实验目的、实验环境（三人的 AI 工具与模型，向 openfar、lyp 确认）、测试与验证（`make qemu` 与 `make grade` 截图，用最终代码运行）、AI 协作开发的经验。
- 交付：`report/sections/T7-logic.md`（报告「三」）、`T7-knowledge.md`（「实验总结」中的对 OS 的理解）、`T7-common.md`（实验目的、实验环境、测试与验证、AI 协作经验），截图放 `report/images/T7-*`。分析类任务，不需要提示词文件。

## 当前进度 / 下一步
- （12-17，openfar 的 Claude 以 nagilix 的身份代做，提交信息标注“（nagilix）”）三个 section 与截图均已完成。下一步：
  - nagilix 本人复核；
  - 环境表中 lyp、nagilix 两行的工具链和 AI 工具沿用 lab5，请本人确认或修改。

## 关键决策与结论
- `T7-logic.md` → 报告「三」；`T7-knowledge.md` → 「六」中的对 OS 的理解；`T7-common.md` → 「一、二、五」和「六」中的 AI 协作经验。
- 实验环境中说明了本 lab 的代码和初稿由 openfar 的 Claude Code 统一完成，各成员复核。

## 验证结果
- 用已提交的最终代码（sync-wsl.sh 导出）截图：`report/images/T7-make-qemu.png`（默认 Stride，exit 程序）、`T7-make-grade.png`（60/60）。
- 图 `T7-lab-logic.png`（`.claude/tools/lab6-diagrams.py lab_logic`）。
- 评测计分：RR 10 + Stride 10 + priority 输出 30 + 自检输出 10 = 60。输出检查不要求顺序，也不检查 sched result 的数值。

## 迭代素材
- 无代码改动。

## 留言
