# T5 Challenge 1：Copy on Write 与 Dirty COW
- 负责人：openfar    DDL：12-05    状态：完成    依赖：T3
- 主要文件：code/kern/mm/*, code/kern/trap/trap.c, code/user/*, report/sections/T5-*

## 要求
- 指导书「扩展练习 Challenge」：在 ucore 中实现 COW（fork 时父子共享只读页，写入时由 page fault 复制）；参考 https://dirtycow.ninja/ ，尝试在 ucore 的 COW 实现中模拟 Dirty COW 错误及其解决方案并解释；提供实现代码、测试用例和设计报告（含 COW 各种状态转换，类似有限状态自动机的说明）。
- COW 不能降低 `make grade` 的得分（必要时用编译开关隔离）。
- 交付：`report/sections/T5-cow.md`、`T5-cow.prompt.md`（实现与测试各一份）。

## 当前进度 / 下一步
- 12-03：完成。代码在提交 `T5: 实现 Copy on Write...`；section `T5-cow.md`、提示词 `T5-cow.prompt.md`（实现、测试各一段）、两张图（`T5-cow-fsm.png`、`T5-dirty-cow.png`）和两张运行截图（`T5-cowtest.png`、`T5-dirtycow.png`）已提交。

## 关键决策与结论
- 编译开关：`code/Makefile` 中 `COW ?= 1`（默认开启，定义 `UCORE_COW`）；`make COW=0` 回到整页复制，切换后要 `make clean`。
- 标记：`PTE_COW 0x100`（RSW bit 8）；共享程度用已有的 `page_ref`。只读页（代码、只读数据）fork 时只读共享、不加 COW。
- `copy_range(share=1)`：可写或已是 COW 的页 → 父子都改为只读 + COW，刷新父进程 TLB；`dup_mmap` 中 `share = COW_ENABLED`。
- 写缺页：`trap.c` 的 `CAUSE_STORE_PAGE_FAULT` 先交 `do_pgfault`（`kern/mm/cow.c`），成功直接 `return` 重新执行；不区分特权级（`do_wait`、`copy_to_user` 在内核态写 COW 页）。引用计数 > 1 复制，= 1 复用。
- 新系统调用 `SYS_cowctl = 32`（`libs/cowctl.h`）：ENABLED / NR_FREE / QUERY / FORCE_WRITE。Dirty COW：FORCE_WRITE 模拟写 `/proc/self/mem`，`COW_FW_BUGGY` 选漏洞逻辑，`COW_FW_RACE` 在打破 COW 后确定性注入一次 madvise 效果；修复逻辑按 Linux 的 `FOLL_COW` + dirty。
- 测试程序：`user/cowtest.c`、`user/dirtycow.c`（`make build-<名> && make qemu`）。

## 验证结果
- 12-03（WSL，gcc 15.1.0，QEMU 4.1.1）：提交版本 `make` 零警告，`make grade` 130/130（COW=1）。cowtest 全部通过（fork 用 8 页，COW=0 时 16 页）；dirtycow 场景 A、B 只读页完好，场景 C 复现漏洞；forktree、waitkill 在 COW=1 下正常；COW=0 下编译零警告、cowtest 跳过、dirtycow 三个场景都不影响父进程。

## 迭代素材
- exit 测例父进程 `waitpid(pid, &code)` 时 `do_wait` 在内核态写 COW 栈页 → 原代码内核态访存错误一律 panic → 缺页分支不区分特权级。
- cowtest 三方共享初稿靠 `yield` 三次假设调度顺序 → 时钟抢占下不可靠 → 改为按引用计数等待。
- waitkill 在 10 秒超时下停在 `kill parent ok.`，COW=0 相同 → 子进程 6 次 yield 要等自旋子进程的 1 秒时间片 → 超时改 40 秒后通过，与 COW 无关。

## 留言
