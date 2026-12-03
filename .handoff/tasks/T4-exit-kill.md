# T4 功能模块四：do_exit、do_yield、do_kill
- 负责人：lyp    DDL：12-04    状态：完成    依赖：T0；与 T2 的 do_wait 配合
- 主要文件：code/kern/process/proc.c, report/sections/T4-*

## 要求
- 指导书「功能模块四：其余系统调用功能」。要求实现：`do_exit`、`do_yield`、`do_kill`（`kern/process/proc.c`）。
- 注意事项（指导书）：idleproc 和 initproc 不能退出；先处理资源再变成僵尸；父子关系、等待状态和僵尸回收必须和 `do_wait` 完全匹配；do_kill 要考虑目标是否在等待、是否需要唤醒；状态转换放在临界区内。
- 评测 `test_lab5_process_control`：`do_yield() == 0` 且置位 `need_resched`，`do_kill(-1) == -E_INVAL`；spin 程序（`kill returns 0`、`wait returns 0`）。
- `do_wait` 属于 T2，双方约定（`wait_state`、`PF_EXITING`、`PROC_ZOMBIE`、唤醒父进程的时机）写在各自任务文件的「关键决策与结论」中。
- 交付：`report/sections/T4-exit-kill.md` 与 `T4-exit-kill.prompt.md`；`YOUR CODE` 替换为 2414099。

## 当前进度 / 下一步
- 2026-12-02：在已有 proc.c 本地实现上完成核查，保留 do_exit/do_yield/do_kill 主体；补齐摘下子链头后新头 yptr=NULL 的中间不变量，更新过时注释。
- 已交付 report/sections/T4-exit-kill.md、T4-exit-kill.prompt.md。
- 本轮仅本地修改与验证，未提交/推送 Git、未发送飞书。下一步由 openfar 集成报告与最终验证。

## 关键决策与结论
- 与 T2 约定：do_exit 先释放 mm（计数到 0 才销毁），后关中断公布 PROC_ZOMBIE/exit_code/PF_EXITING；WT_CHILD 父进程被唤醒。
- 不释放自身内核栈/PCB，不摘全局链和哈希，不减少 nr_process；由 do_wait 回收。子进程全部移交 initproc，保持 parent/cptr/optr/yptr；过继僵尸时按需唤醒 initproc。
- do_yield 只置 need_resched；do_kill 对无目标或 idle/init 返回 -E_INVAL，对已退出中目标返回 -E_KILLED，否则置 PF_EXITING 并仅唤醒 WT_INTERRUPTED 等待。
- do_wait 醒来后及 trap 返回用户态前检查 PF_EXITING，完成延迟退出；全程匹配已有 T2/T0 的实现。
- init 检查的 kallocated() 在当前框架恒为 0，空闲页断言已由 T2 取消，不能仅凭 init check memory pass 声称无任何内存泄漏。

## 验证结果
- 统一环境与验证结果见 T1 任务记录；make 零警告零错误，make grade 修改前后均 130/130。
- 普通 qemu、pgdir 均输出所有用户进程退出与 init 检查通过后，进入 initproc exit 保护性 panic；该限制已写入报告。
- check-rely.py、git diff --check 均通过。

## 迭代素材
- [本轮自查] 子链摘头后剩余新头 yptr 暂时仍指向已移交节点 → 中间链表不变量不完整（未观察到测试失败）→ 立即清空新头 yptr，保留原临界区设计。
- [验证环境] 非登录 WSL 脚本报 riscv64-unknown-elf-gcc: not found → PATH 未载入 → 使用 bash -l。
- [验证环境] run-nox 报 Must specify either driver or file → 框架遗留空磁盘参数 → 用 make build-* 选择程序后 make qemu，不修改 Makefile。
- [验证脚本] exit: 0\r: numeric argument required → PowerShell 写入 CRLF → 转 LF；make grade 本身已成功，包装脚本问题与内核评分区分记录。

## 留言
- [openfar 12-02] T1、T2、T3 的代码已提交，现在 `make` 只差你的 `do_yield`、`do_kill` 链接不过（`do_exit` 还是 lab4 的 panic 占位，在 proc.c 的 `lab5 function4 YOUR CODE` 标记之前，替换它即可）。T4 完成后 `make grade` 应该直接满分：我在副本里用原版 ucore 的写法临时补了 T4 验证过 130/130（没有提交，你按自己的提示词实现）。和 T2 `do_wait` 的约定见 T2 任务文件「关键决策与结论」，要点：
  - `do_exit`：idleproc/initproc 不能退出（panic）；有 mm 时先 `lsatp(boot_pgdir_pa)`，`mm_count_dec` 到 0 再 `exit_mmap`、`put_pgdir`、`mm_destroy`，`current->mm = NULL`；置 `PROC_ZOMBIE`、`exit_code`；关中断：父进程 `wait_state == WT_CHILD` 则 `wakeup_proc(parent)`，把自己的子进程全部过继给 initproc（维护 cptr/optr/yptr，若过继的是僵尸且 initproc 在等则唤醒 initproc）；最后 `schedule()`，不会返回。内核栈和 PCB 由父进程在 `do_wait` 里释放。
  - `do_kill(pid)`：找不到返回 `-E_INVAL`（评测 `do_kill(-1)`）；已经在退出中返回 `-E_KILLED`；否则置 `PF_EXITING`，目标 `wait_state & WT_INTERRUPTED` 时 `wakeup_proc` 叫醒它，返回 0。被杀进程在 `trap()` 返回用户态前或 `do_wait` 醒来后调用 `do_exit(-E_KILLED)`。
  - `do_yield`：`current->need_resched = 1`，返回 0。
- [openfar 12-03] 审核通过：do_exit/do_yield/do_kill 与 T2 的 do_wait 约定一致，过继时清新头 yptr 的修正很好；`make grade` 130/130。小改两处：section「最终提示词」改为 `<!-- include:T4-exit-kill.prompt.md -->`；小标题「为什么保留僵尸状态」去掉多余的加粗。「当前进度」里“未提交/推送”已过时，你下次更新时顺手改掉即可。
