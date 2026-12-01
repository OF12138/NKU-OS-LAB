# T7 整体逻辑分析；知识点与 OS 原理对应
- 负责人：nagilix    DDL：12-05    状态：进行中    依赖：T1～T4（对照最终代码核实）
- 主要文件：report/sections/T7-*

## 要求
- 指导书「实验报告要求」：
  1. 说明对本章节整体逻辑线的理解，即本章节是按照什么顺序、围绕哪些功能逐步实现的（系统调用 → 第一个用户进程 → fork → exit/wait）。流程图画成图片，不要用字符画。
  2. 列出本实验中重要的知识点及对应的 OS 原理知识点，简要说明二者的含义、关系和差异。
  3. 列出 OS 原理中很重要、但在本实验中没有对应上的知识点。
- 交付：`report/sections/T7-logic.md`（整体逻辑，放在报告「三」）与 `report/sections/T7-knowledge.md`（知识点，放在「实验总结」）。

## 当前进度 / 下一步
- 12-01：已拉取官网 Lab 5 指导书核对要求，完成 `report/sections/T7-logic.md` 初稿、`report/sections/T7-knowledge.md` 初稿，并按全组统一黑白直角工科规范绘制生成流程图 `report/images/T7-lifecycle-flow.png`（2880x1660）。
- 下一步：待 T1-T4 代码全部合入 `lab5` 后，对照 `trap.c`、`syscall.c`、`proc.c`、`vmm.c`、`pmm.c` 最终实现逐一核实函数细节描述并完结收口。

## 关键决策与结论
- **整体逻辑拆解**：围绕指导书四条主线，按“T0 双向异常返回 + 模块一系统调用通道 -> 模块二从内核线程过渡装载首个用户进程 -> 模块三复制用户进程地址空间与进程树关系 -> 模块四 `do_exit`/`do_yield`/`do_kill` 与 `do_wait` 及时间片抢占收尾闭环”展开因果递进说明。
- **流程图设计**：`report/images/T7-lifecycle-flow.png` 以虚线划分 S 态与 U 态特权级边界，上半区按四列展示模块一至模块四及调度/返回路径的控制流交互，下半区展示 U 态受限执行及 `ecall`/中断陷入闭环。
- **原理对照覆盖**：涵盖特权级隔离与 `sscratch` 双栈切换、系统调用陷入与 `user_mem_check` 边界校验、ELF 装载与伪造异常返回首入 U 态、VMA 与独立页表、`fork` 深拷贝与 COW、`exit`/`wait` 僵尸回收与孤儿托孤、时钟抢占 `need_resched` 共 7 项核心对照，以及外存按需分页、完整信号机制、MLFQ/CFS 高级调度、多核阻塞同步、多线程与标准 IPC 共 5 项未覆盖原理点。

## 验证结果
- 视觉走读核验 `report/images/T7-lifecycle-flow.png`：黑白直角矩形、宋体 + Times New Roman + Consolas 字体、箭头与标签间距正常，无重叠裁切。
- 格式自检：Zero Emoji、禁用 `<center>`、图题全角空格（`图 T7-1　...`）、Markdownlint 段落与列表空行检查均通过。

## 迭代素材
- 流程图首版渲染排查：首版 13.4x8.3 画布下，列 1 与列 2 间距 0.50 英寸导致 `sys_exec`、`sys_fork`、`exit/wait` 标签紧贴矩形边框，且左侧 `S 态（Supervisor 内核态）` 尾括号触碰首入 U 态竖向箭头 → 将画布扩至 14.4x8.3、列间距扩至 0.84-0.86 英寸并将首入 U 态箭头右移至 `x=2.45` 后重新渲染解决。

## 留言
