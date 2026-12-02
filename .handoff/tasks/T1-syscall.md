# T1 功能模块一：用户态系统调用
- 负责人：lyp    DDL：12-02    状态：待开始    依赖：T0
- 主要文件：code/kern/trap/trap.c, code/kern/syscall/syscall.c, report/sections/T1-*

## 要求
- 指导书「功能模块一：用户态系统调用功能」。需要更新和完善：`exception_handler`（`kern/trap/trap.c`，只需关注 `CAUSE_USER_ECALL`）、`syscall`，以及 `sys_exit`、`sys_fork`、`sys_wait`、`sys_exec`、`sys_yield`、`sys_kill`、`sys_getpid`、`sys_putc`、`sys_pgdir`（`kern/syscall/syscall.c`）。
- 注意事项（指导书）：a0 为系统调用号，a1～a5 为参数；识别到用户态 ecall 后 `epc` 要前移；分发表要检查边界，非法编号不能当作有效请求；用户指针要结合 `user_mem_check` 检查。
- 评测 `test_lab5_syscall`：`SYS_getpid` 后 `epc` 从 0x1000 变成 0x1004、a0 为当前 pid；编号 0 返回 `-E_INVAL`。
- 交付：`report/sections/T1-syscall.md`（按模板「功能模块」写：功能描述、最终提示词、实现迭代过程）和四段式提示词 `T1-syscall.prompt.md`。
- 标记 `lab5 function1 YOUR CODE` 中的 `YOUR CODE` 替换为 2414099。

## 当前进度 / 下一步
- 待开始。

## 关键决策与结论

## 验证结果

## 迭代素材

## 留言
- [openfar 12-02] T2/T3 依赖 T1 才能编译运行，T1 的代码我已先写好并提交（`T1: 实现用户态系统调用分发...`），提交前已用 `make grade` 验证（副本中临时补 T4 后 130/130）。由于代码是我实现的，标记写的是 2411264；你若重写或大改，换成你的学号即可。你还需要完成：report/sections/T1-syscall.md 和 T1-syscall.prompt.md（模板「功能模块」），状态由你来改。要点供写报告用：
  - `exception_handler`（trap.c）挪到 `lab5 function1 ... update exception_handler` 标记之后：`CAUSE_USER_ECALL` → `epc += 4` 再 `syscall()`（必须先改 epc，sys_exec 会整体改写 tf）；内核态 `ebreak` 且 `a7 == 10` 是 T2 的 kernel_execve，走 `syscall()` + `kernel_execve_ret`；用户态访存异常/非法指令打印原因后 `do_exit(-E_KILLED)`（faultread、testbss 依赖），内核态访存异常 panic。
  - `syscall()`：`0 <= num < NUM_SYSCALLS` 且表项非 NULL 才分发（表是按编号初始化的稀疏数组，SYS_putc=30），否则打印一行并返回 `-E_INVAL`（评测用编号 0 测这一点，原版 ucore 在这里 panic）。sys_* 必须定义在分发表之前（框架把标记放在表后面），所以 syscall.c 里有两处 `lab5 function1` 标记。
  - `sys_pgdir`：框架删掉了 `print_pgdir`（pmm.h 只有声明），这里直接返回 0；pgdir 测例只检查用户程序自己的输出。
  - 用户指针检查放在 do_* 里：`do_wait` 检查 `code_store` 可写（badarg 传 0xC0000000），`do_execve` 检查 `name` 可读。
  - 迭代素材：评测要求编号 0 返回 `-E_INVAL` 而不是 panic；`test_lab5_syscall` 把 epc 设为 0x1000（未映射），所以 ecall 分支不能像 lab3 那样读指令判断长度，只能固定 +4。
