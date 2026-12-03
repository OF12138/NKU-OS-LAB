## 功能模块一：用户态系统调用功能

**负责人：** 2414099-李云鹏（lyp）。系统调用主链由 openfar 先行实现（保留 2411264 标记），本任务在其基础上完成主链核查、实际页表查看功能补全与测试验证。

### 模块功能描述

需要实现或完善的接口位于 `kern/trap/trap.c` 与 `kern/syscall/syscall.c`：

```c
void exception_handler(struct trapframe *tf);
void syscall(void);
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

**1. 系统调用的整体链路。** 用户态库函数将系统调用号放入 `a0`，至多五个参数依次放入 `a1`～`a5`，随后执行 `ecall` 陷入内核。异常入口保存用户态寄存器，`trap()` 将本次现场记录到 `current->tf`；`exception_handler()` 识别出 `CAUSE_USER_ECALL` 后，先将 `tf->epc` 加 4，再调用 `syscall()`。`syscall()` 校验调用号与分发表项，取出 `a1`～`a5` 填入 `arg[]`，调用对应的 `sys_*` 包装函数，并将返回值写回 `tf->gpr.a0`。最后异常返回路径恢复寄存器，由 `sret` 回到用户态的下一条指令继续执行。

**2. `epc` 推进的长度与时机。** RISC-V 中的 `ecall` 固定为 4 字节指令，这里直接将 `epc += 4`，不采用普通断点的变长指令探测方式——课程测例会将 `epc` 设为未映射地址 `0x1000`，如果内核试图读取该地址判断指令长度，会直接触发缺页异常。此外，`epc += 4` 必须在调用 `syscall()` 之前完成：当执行 `sys_exec` 时，`load_icode()` 会用新程序的入口地址重建 `trapframe`，若在分发返回后再递增 `epc`，就会把新程序的入口错误地向后偏移 4 字节。

**3. 包装函数与分发表校验。** 九个 `sys_*` 包装函数负责解包参数并转交对应的内核实现：

| 包装函数 | 内核动作 | 关键语义 |
|---|---|---|
| `sys_exit` | `do_exit((int)arg[0])` | 进程退出，正常情况下不再返回 |
| `sys_fork` | `do_fork(0, tf->gpr.sp, tf)` | 复制当前进程，子进程返回值 `0` 由 `copy_thread` 设置 |
| `sys_wait` | `do_wait(pid, store)` | `pid == 0` 等待任意子进程，`store` 允许为 `NULL` |
| `sys_exec` | `do_execve(name, len, binary, size)` | 装载新程序并由 `load_icode` 重建 `trapframe` |
| `sys_yield` | `do_yield()` | 置位调度标志，主动让出 CPU |
| `sys_kill` | `do_kill(pid)` | 向目标进程发出延迟退出请求 |
| `sys_getpid` | 返回 `current->pid` | 直接读取当前进程 PID，不涉及用户指针 |
| `sys_putc` | `cputchar(c)`，返回 `0` | 由内核代为输出单个字符 |
| `sys_pgdir` | 只读遍历当前 Sv39 页表，返回 `0` | 打印叶子映射的 VA、PA、页大小与权限 |

系统调用分发表 `syscalls[]` 是一个稀疏数组（例如 `SYS_putc = 30`、`SYS_pgdir = 31`），仅检查上界并不充分——像编号 `5` 虽在数组范围内，对应的表项却是 `NULL`。因此 `syscall()` 同时检查调用号非负、严格小于 `NUM_SYSCALLS` 且对应表项非空；对一切非法或未实现的调用号统一返回 `-E_INVAL`，避免用户态错误请求导致内核崩溃。

用户指针的合法性检查下沉到具体的 `do_*` 执行层：`do_wait` 对非空的退出码指针检查可写性，`do_execve` 对程序名缓冲区检查可读性。需要说明的是，当前 `exec` 装载的是编译时链接进内核镜像的用户程序，对任意不可信 ELF 映像的 `binary`/`size` 边界校验超出当前 `load_icode` 的实现范围。

**4. `sys_pgdir` 的 Sv39 页表遍历。** `sys_pgdir` 调用新增的 `static print_pgdir_level()` 对当前进程的 Sv39 三级页表进行只读遍历：每级最多扫描 512 项，跳过 `PTE_V == 0` 的无效表项；若 `R`/`W`/`X` 任一位非零，则将其视为叶子映射并输出虚拟地址、物理地址、映射大小与权限位（同时兼容 4 KiB、2 MiB 和 1 GiB 页）；否则在 `level > 0` 时通过 `KADDR()` 将下一级页表物理地址转为内核虚拟地址继续递归。输出虚拟地址时按 Sv39 规范对第 38 位做符号扩展，以正确显示高地址的内核映射。整个遍历过程完全只读，不分配物理页，也不修改任何页表项权限或引用计数。

### 最终提示词

<!-- include:T1-syscall.prompt.md -->

### 实现迭代过程

1. **系统调用主链核查。** 先行实现的系统调用主链已覆盖两个关键细节：对非法或空表项调用号返回 `-E_INVAL` 而非触发 `panic`；对 `CAUSE_USER_ECALL` 固定将 `epc += 4`，避免读取评测中未映射的 `0x1000` 地址。联调实测 `make grade` 达到 130/130，确认主链逻辑正确后予以沿用。
2. **补齐 `sys_pgdir` 实际页表遍历。** 自查发现原有 `sys_pgdir` 仅直接返回 `0`，而课程的 `pgdir` 测例只检查用户程序打印的通过字样，并未校验页表内容本身。据此补充了只读 Sv39 多级页表遍历函数 `print_pgdir_level`，逐级解析并输出叶子映射；手动运行 `pgdir` 后，可以观察到用户态 `ur-x` / `urw-` 页面以及高地址的内核 `srwx` 映射。

### 测试与验证

在 WSL Ubuntu-22.04（SiFive GCC 10.2.0、QEMU 4.1.1 / OpenSBI v0.4）环境下验证：`make` 零警告、零错误；`make grade` 的全部 13 个用户用例通过，总分 130/130；单独运行 `pgdir` 可正确输出当前进程的用户态与内核态页表映射。

复现命令：配置 QEMU 4.1.1 后执行 `make build-pgdir && make qemu` 与 `make grade`。
