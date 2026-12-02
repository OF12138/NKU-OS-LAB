# T3 功能模块三：复制用户进程
- 负责人：openfar    DDL：12-04    状态：完成    依赖：T0
- 主要文件：code/kern/process/proc.c, code/kern/mm/vmm.c, code/kern/mm/pmm.c, report/sections/T3-*

## 要求
- 指导书「功能模块三」。需要更新和完善：`do_fork`、`copy_mm`（`kern/process/proc.c`）、`dup_mmap`（`kern/mm/vmm.c`）、`copy_range`（`kern/mm/pmm.c`）。
- 注意事项（指导书）：do_fork 要建立 trapframe、内核栈、进程关系（`set_links`）和 PID；copy_mm 区分共享与复制；dup_mmap 保持 vma 顺序和权限；copy_range 复制页内容并建立映射、维护引用计数。
- 评测：forktest 等用户程序（`I am child 31` … `forktest pass.`）。
- 交付：`report/sections/T3-fork-copy.md` 与 `T3-fork-copy.prompt.md`。

## 当前进度 / 下一步
- 12-02：完成（与 T2 同一个代码提交），section、提示词和图 `T3-fork-copy.png` 已提交。T5（COW）在 `copy_range` 的 `share` 参数和缺页处理上继续。

## 关键决策与结论
- `do_fork`：断言 `current->wait_state == 0`；用 `set_links` 代替 lab4 的 `list_add` + `nr_process++`（`set_links` 自带计数）。
- `copy_mm`：`current->mm == NULL` 返回 0；`CLONE_VM` 共享；否则 `mm_create` + `setup_pgdir` + `lock_mm` 下 `dup_mmap`。失败清理：`exit_mmap` → `put_pgdir` → `mm_destroy`。
- `dup_mmap`（框架只有声明）：逐个 vma 复制后 `copy_range(..., share=0)`。
- `copy_range`：页表不存在按 PTSIZE 跳；有效 PTE 分配新页、`memcpy`、`page_insert(to, npage, start, *ptep & PTE_USER)`。`share` 未使用，留给 T5。

## 验证结果
- 12-02：同 T2（副本中临时补 T4 后 `make grade` 130/130，forktest 通过；forktree 通过）。exit/yield/badarg 回收后空闲页 31584→31584，fork 复制的页和页表全部释放。

## 迭代素材
- lab4 的 `do_fork` 自己 `nr_process++`，lab5 的 `set_links` 也会加 → 只保留 `set_links`，否则 `init_main` 的 `assert(nr_process == 2)` 会失败。
- 框架 `vmm.h` 声明了 `dup_mmap` 但 `vmm.c` 没有定义 → 本任务实现。
- forktest 卡在空闲页断言 → 用 exit/yield/badarg 的前后页数确认 fork 路径无泄漏，问题在 SLOB 缓存（见 T2）。

## 留言

- [lyp 12-02] T4 本地完成 do_exit/do_yield/do_kill 核查，proc.c 仅涉及 T4 区域，新增摘下子链头后新头 yptr 清空；与 do_wait 的 WT_CHILD/PF_EXITING/僵尸回收约定一致。make grade 130/130；未提交推送，详见 T4 任务。
