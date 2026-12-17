# T8 集成：report.md、prompt.md、最终 make grade
- 负责人：openfar    DDL：12-20    状态：待开始    依赖：T0～T7
- 主要文件：report/report.md, report/prompt.md

## 要求
- 审核各成员 section（内容正确、符合模板、截图真实），用 `.claude/tools/merge-report.py` 按模板顺序合并 report.md 与 prompt.md（新 lab 需先调整脚本 `init()` 里的 section 名）。
- 报告顺序：一 实验目的、二 实验环境、三 整体逻辑（T7）、四 功能模块一（T1 + T4 任务三）、功能模块二（T2）、功能模块三（T3）、Challenge 1（T5）、Challenge 2（T6）、五 测试与验证、六 实验总结（T7）。
- 最终代码在统一环境下 `make` 零警告、`make qemu` 正常、`make grade` 满分；确认所有 `YOUR CODE` 已替换为学号。

## 当前进度 / 下一步

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
