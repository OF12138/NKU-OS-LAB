## 分支任务：gdb 调试系统调用以及返回

**负责人：** 2414099-李云鹏（lyp）

### 1. 调试目标与环境

本任务通过“双 GDB”协同调试，完整观察一次系统调用如何借由 `ecall` 从 U 态陷入 S 态内核，再经 `sret` 返回原用户程序。实验选取 `hello` 用户程序中的 `getpid()` 作为观察对象，原因有两点：一是 `getpid` 的内核实现仅返回 `current->pid`，返回值直观、易于核对；二是仓库默认启动的 `exit` 程序既未调用 `getpid`，其 `exit` 系统调用本身也不会返回原用户程序，无法展示同一次调用的完整往返闭环。

实验在 WSL 环境下进行，按全组统一约定使用带调试信息的 QEMU 4.1.1（源码位于 `/home/lenovo/Environment/qemu-4.1.1/`）。调试过程共开启三个终端，分工如下：

| 终端 | 执行内容 | 观察对象 |
|---|---|---|
| 终端 1 | `make debug` | 启动 QEMU，输出 ucore 串口信息 |
| 终端 2 | 普通 GDB attach QEMU 进程 | 模拟器自身的 C 源码与模拟 CPU 状态 `env` |
| 终端 3 | `make gdb` 启动 RISC-V GDB | 客户机 ucore 与用户程序的汇编指令及寄存器 |

需要注意的是，两个 GDB 处于不同的抽象层次：终端 3 的 `si` 推进一条客户机 RISC-V 指令，而终端 2 的 `n` 推进宿主机上 QEMU 的 C 语句。一旦 QEMU 被终端 2 的断点暂停，整个模拟器的执行循环都会挂起，终端 3 此前发出的单步请求也随之阻塞，必须先在终端 2 执行 `c` 恢复 QEMU，客户机侧才能继续推进。

### 2. 从用户态 `getpid` 定位到 `ecall`

先在 `code/` 目录下构建 `hello` 并启动调试会话：

```bash
make build-hello
make debug
```

分别在终端 2（attach QEMU）与终端 3（`make gdb`）完成连接后，先确保终端 2 处于 `Continuing` 状态，避免阻塞客户机启动。接着在终端 3 加载用户程序符号表并在 `getpid` 处设置断点：

```gdb
add-symbol-file obj/__user_hello.out
b getpid
c
```

加载符号表时若提示确认，输入 `y`。这一步有两个细节值得说明：其一，`make gdb` 默认只加载内核符号 `bin/kernel`，而用户程序是独立编译链接的 ELF、再作为原始字节流嵌入内核镜像的，因此必须显式加载 `obj/__user_hello.out` 才能识别用户态函数符号；其二，用户态与内核态均存在名为 `syscall` 的函数，直接对 `syscall` 下断点容易混淆，从用户态 `getpid` 入口切入更加清晰。

用户态从 `main` 到 `ecall` 的调用链如下：

```text
user/hello.c: main
  → user/libs/ulib.c: getpid
  → user/libs/syscall.c: sys_getpid
  → syscall(SYS_getpid)
  → ecall
```

命中断点后，在终端 3 交替执行 `x/i $pc` 与 `si`，直至当前反汇编指令显示为 `ecall` 时停止单步，使其保持在“即将执行但尚未执行”的状态。

按本实验的 RISC-V 系统调用 ABI，调用号与返回值均通过 `a0` 传递，其余参数依次放入 `a1`～`a5`。结合 `libs/unistd.h` 中的定义 `SYS_getpid = 18`，执行该 `ecall` 时传入的系统调用号应为 `18`。（注：本次保留的截图聚焦于异常陷入与返回边界，未额外截取进入 `ecall` 前 `a0 = 18` 的寄存器读数；上述调用号对应关系由用户态调用链与源码定义确认。）

### 3. QEMU 如何处理 `ecall` 并进入内核

#### 3.1 调试操作与实测状态

在终端 3 停于 `ecall` 后，切回终端 2 按 `Ctrl+C` 暂停 QEMU，设置一次性条件断点并恢复运行：

```gdb
tbreak riscv_raise_exception if exception == 8
c
```

随后在终端 3 执行 `si` 触发该 `ecall`，终端 2 立刻命中断点。这里需要区分两个容易混淆的编号：`exception == 8` 是 RISC-V 硬件架构定义的异常原因号（`CAUSE_USER_ECALL`，表示 U 态发起的环境调用），而 `18` 是 ucore 在操作系统层定义的 `SYS_getpid` 系统调用号。

在终端 2 查看异常抛出瞬间的模拟 CPU 状态，再直接将断点推进至异常投递函数 `riscv_cpu_do_interrupt`：

```gdb
p env->priv
p/x env->pc
tbreak riscv_cpu_do_interrupt
c
```

命中 `riscv_cpu_do_interrupt` 后，使用 `n` 单步跟踪，待 `riscv_cpu_set_mode(env, PRV_S);` 执行完毕后停止，再逐条读取关键状态：

```gdb
p env->priv
p/x env->scause
p/x env->sepc
p/x env->pc
```

<p align="center"><img src="../images/T6-priv-change.png" width="95%"></p>
<p align="center">图 6-1　ecall 的处理：右侧 ucore 停在 0x8000a0 的 ecall，中间 QEMU 把模拟 CPU 的特权级由 0（U）切换为 1（S）</p>

截图中直接观测到的状态变化汇总如下：

| 检查项 | 实测值 | 含义 |
|---|---|---|
| 执行 `ecall` 前的客户机 PC | `0x8000a0` | 用户库中 `ecall` 指令的虚拟地址 |
| `env->priv` | `0 → 1` | 特权级由 U 态（0）切换为 S 态（1） |
| `env->scause` | `0x8` | 来自用户态的 ECALL 同步异常 |
| `env->sepc` | `0x8000a0` | 保存触发异常的指令地址 |
| 更新后的 `env->pc` | `0xffffffffc0200f14` | 跳转至 ucore 内核异常入口 |

#### 3.2 QEMU 4.1.1 源码关键流程

结合 QEMU 4.1.1 源码，一次 `ecall` 的模拟执行跨越了“指令翻译”与“异常投递”四个衔接环节：

1. **翻译阶段生成异常操作**：`target/riscv/insn_trans/trans_privileged.inc.c` 中的 `trans_ecall` 调用 `generate_exception`；后者位于 `target/riscv/translate.c`，负责生成保存当前客户机 PC 以及调用异常 helper 的 TCG 中间操作。
2. **运行时抛出异常并退出翻译块**：翻译后的宿主机代码执行到该指令时，经 `helper_raise_exception` 进入 `target/riscv/op_helper.c` 的 `riscv_raise_exception`，将异常号写入 `cs->exception_index`，随即调用 `cpu_loop_exit_restore` 跳出当前翻译块、回到主执行循环。需要注意，此时仅完成了“异常登记”，尚未发生 U→S 的特权级切换。
3. **主循环投递并修正异常原因**：回到执行循环后，QEMU 调用 `target/riscv/cpu_helper.c` 中的 `riscv_cpu_do_interrupt` 处理挂起异常。该函数会先结合当前特权级对异常原因做修正（QEMU 4.1.1 翻译阶段统一生成 U 态 ECALL 原因，再于此处按发起异常时的特权级映射；本次来自 U 态，因此仍为 `8`），再依据当前特权级与 `medeleg` 委托寄存器决定交由 M 态还是 S 态处理。
4. **建立 S 态现场并切换特权级**：本次异常被委托至 S 态分支。函数将原 `SIE` 保存至 `SPIE`、原特权级保存至 `SPP` 并清除 `SIE`，随后写入 `scause`、`sepc` 与附加异常信息，依据 `stvec` 基地址设置新的 `env->pc`（同步 ECALL 不使用异步中断的向量偏移），最后调用 `riscv_cpu_set_mode(env, PRV_S)` 将特权级切入 S 态。

上述源码与截图完全吻合：在 QEMU 中，“硬件自动跳转并切换特权级”本质上就是对 `CPURISCVState` 结构体字段的软件赋值。值得一提的是，QEMU 4.1.1 并未单独为 `sstatus` 开辟字段，而是将其作为 `env->mstatus` 的受限视图共享状态位，因此函数内直接更新 `env->mstatus` 即可同步完成 S 态控制位的保存与切换。

### 4. 内核完成 `getpid` 并准备异常返回

当 QEMU 将 `env->pc` 更新为内核异常入口 `0xffffffffc0200f14` 后，控制权正式移交 ucore。本次两张截图主要定格在陷入内核与返回用户态两个特权级边界，其间的内核处理流程可结合仓库源码梳理如下：

```text
__alltraps / SAVE_ALL
  → trap
  → exception_handler（tf->epc += 4）
  → syscall（按 a0 分发）
  → sys_getpid（返回 current->pid）
  → 将返回值写回 tf->gpr.a0
  → __trapret / RESTORE_ALL
  → sret
```

具体而言，`SAVE_ALL` 先通过 `sscratch` 切换至内核栈，并在栈上保存全部通用寄存器与相关 CSR；`exception_handler` 识别出 `CAUSE_USER_ECALL` 后，先将 `tf->epc` 增加 `4` 以越过已执行的 `ecall`，再调用 `syscall` 查表分发至 `sys_getpid`；`sys_getpid` 返回当前进程的 `current->pid` 并由 `syscall` 写回 `tf->gpr.a0`；最后 `__trapret` 中的 `RESTORE_ALL` 恢复 `sstatus`、`sepc`、通用寄存器及用户栈指针，为 `sret` 做好准备。

这里清晰体现了**硬件（模拟器）与操作系统内核的职责分工**：QEMU 模拟的硬件异常机制只负责将 `sepc` 设为触发异常的 `ecall` 本身（`0x8000a0`），而将返回地址推进到下一条指令（`0x8000a4`）是由 ucore 的 `tf->epc += 4` 完成的。若内核漏掉这一步，`sret` 返回用户态后就会原地重复执行同一条 `ecall`。

### 5. 跟踪 `sret` 返回用户态

#### 5.1 调试操作与实测状态

先在终端 2 输入 `c` 恢复 QEMU，使终端 3 之前的 `si` 得以完成。随后在终端 3 对当前源码中 `sret` 所在行设置一次性断点，并检查返回前的指令与返回值寄存器 `a0`：

```gdb
tbreak kern/trap/trapentry.S:187
c
x/i $pc
i r a0
```

断点命中 `__trapret+86`（地址 `0xffffffffc0200fda`），反汇编显示为 `sret`，此时 `a0 = 2`。由于 GDB 停在某行时该行尚未执行，直接停在 `sret` 即可观察执行前的完整现场，无需额外向前寻找上一条指令（具体行号与地址以本次编译构建为准）。

接着切到终端 2，按 `Ctrl+C` 暂停 QEMU，在 `helper_sret` 处下一次性断点并继续：

```gdb
tbreak helper_sret
c
```

回到终端 3 执行 `si`，终端 2 随即命中 `helper_sret`。在终端 2 连续使用 `n` 单步至 `return retpc;` 所在行（执行 `return` 之前），检查特权级与返回目标地址：

```gdb
p env->priv
p/x retpc
```

确认无误后，在终端 2 输入 `c` 恢复 QEMU，等待终端 3 的单步完成，再在终端 3 反汇编当前指令及后续指令序列：

```gdb
x/i $pc
x/7i $pc
```

<p align="center"><img src="../images/T6-sret.png" width="95%"></p>
<p align="center">图 6-2　sret 的处理：中间 QEMU 已把特权级恢复为 U 态并算出返回地址，右侧 ucore 经 sret 回到用户库的下一条指令</p>

关键观测结果汇总如下：

| 检查项 | 实测值 | 结论 |
|---|---|---|
| 执行 `sret` 前的 PC | `0xffffffffc0200fda` | 位于内核异常返回路径 `__trapret` |
| 执行 `sret` 前的 `a0` | `2` | 已恢复系统调用返回值，与启动输出的 `hello` PID（2）一致 |
| `helper_sret` 返回前的 `env->priv` | `0` | 模拟 CPU 已切回 U 态 |
| `retpc` | `0x8000a4` | 返回目标恰好等于 `0x8000a0 + 4` |
| 客户机单步完成后的 PC | `0x8000a4` | 控制流已实际回到用户态代码 |
| 返回后的当前指令 | `sd a0,28(sp)` | 用户库将 `a0` 中的返回值存入局部变量 |

#### 5.2 QEMU 4.1.1 的恢复逻辑

与 `ecall` 类似，`sret` 同样分为翻译与运行两步：`trans_sret` 在翻译阶段生成对 `helper_sret` 的调用，并安排将其返回值写回客户机 PC。运行时，`target/riscv/op_helper.c` 中的 `helper_sret` 先校验当前特权级、返回地址对齐及 `TSR` 限制，再从 `env->sepc` 读取返回目标 `retpc`，并从 `mstatus.SPP` 提取异常前的特权级 `prev_priv`。

按本实验使用的 **QEMU 4.1.1 源码实现**，`helper_sret` 会将 `SPIE` 恢复至 `SIE`，随后将 `SPIE` 清零、将 `SPP` 设为 U 态，调用 `riscv_cpu_set_mode(env, prev_priv)` 切回目标特权级（本次 `prev_priv = 0`，即 U 态），写回 `mstatus` 并返回 `retpc`。（注：此处将 `SPIE` 清零属于 QEMU 4.1.1 这一特定版本的实现行为，并非所有 RISC-V 规范版本或新版 QEMU 的通用行为。）

需要留意一个验证细节：在 `return retpc;` 之前，`env->priv` 已经变为 `0`，但 `helper_sret` 本身只是返回目标地址，真正将其写回客户机 PC 由外层翻译生成的 TCG 代码衔接完成。因此，仅在终端 2 看到 `retpc = 0x8000a4` 尚不足以证明客户机已经落地，还必须恢复 QEMU 让终端 3 的 `si` 完成，再确认客户机 `$pc` 确实落在 `0x8000a4` 处的 `sd a0,28(sp)`。上面的截图同时给出了这两层证据。

### 6. TCG 指令翻译及与 Lab2 地址翻译的联系

**TCG（Tiny Code Generator）** 是 QEMU 实现动态二进制翻译的核心引擎。由于宿主机 CPU（x86_64）无法直接执行客户机（RISC-V）指令，QEMU 在运行时会以基本块（Translation Block，TB）为单位解码客户机指令，先翻译为与架构无关的 TCG 中间操作，再编译为宿主机原生机器码并缓存复用；对于特权切换、CSR 维护等复杂语义，TCG 则通过生成对 C helper 函数的调用来完成。

本次调试的 `ecall` 与 `sret` 在 TCG 框架下的完整路径可以对照如下：

```text
ecall → trans_ecall → 生成异常相关 TCG 操作
      → 运行时 helper_raise_exception → riscv_raise_exception
      → CPU 执行循环 → riscv_cpu_do_interrupt

sret  → trans_sret → 生成调用 helper_sret 并写回 PC 的 TCG 操作
      → 运行时 helper_sret → 恢复状态并返回目标地址 → 写回客户机 PC
```

这里容易产生一个误解：看到 `trans_*` 中调用了 `gen_helper_*`，便以为翻译阶段就已经执行了该指令的硬件语义。实际上，`gen_helper_*` 只是在**生成**“运行时去调用对应 helper”的中间代码；真正改变 `env->priv`、`sepc`、`pc` 的是运行阶段的异常函数与 `helper_sret`。本次调试的断点正落在运行阶段，而 `trans_ecall`、`trans_sret` 的翻译逻辑通过阅读 QEMU 4.1.1 源码确认——并且由于 TB 存在缓存复用机制，指令再次执行时也未必会重新进入 `trans_*`。

回看 Lab2 的双 GDB 实验，它同样运行在 QEMU 的 TCG 框架之下，但当时聚焦的是另一种“翻译”——**访存地址翻译**。两者的区别与联系如下：

| 比较项 | TCG 指令翻译 | Lab2 的地址翻译 |
|---|---|---|
| 输入与输出 | 客户机指令 → TCG 中间操作 → 宿主机机器码 | 客户机虚拟地址（GVA） → 客户机物理地址（GPA） |
| 核心目的 | 让宿主机模拟执行客户机指令的语义 | 模拟硬件 MMU、多级页表遍历与访问权限检查 |
| 典型路径 | `trans_ecall`、`trans_sret`、代码生成与 C helper | SoftMMU / 软件 TLB 路径、RISC-V 页表遍历 `get_physical_address` |
| 两者联系 | TCG 翻译访存指令时生成对内存访问辅助路径的调用 | 当软件 TLB 未命中时触发页表遍历，结果供翻译后的客户机访存指令使用 |

由此可见，Lab2 的实验确实处于 TCG 执行体系之中：客户机内核的取指与访存都是由 TCG 翻译后的宿主机代码及其辅助函数驱动的，地址转换正是模拟访存指令时不可或缺的一环。但二者分属不同层次——**TCG 指令翻译不等同于虚拟地址到物理地址的转换**，且由于软件 TLB 缓存的存在，翻译后的访存代码在 TLB 命中时走快速路径，并非每次访存都要重新遍历页表。

### 7. 调试迭代与体会

#### 7.1 调试排错与大模型协作记录

本次实验由本人实际操作三个终端并截取关键状态，过程中与大模型（Codex）结合仓库源码、实验指导书和终端截图定位下一步动作与排查异常。遇到的主要问题与调整如下：

| 情景或错误 | 排查思路与模型分析 | 实际调整与结论 |
|---|---|---|
| 命中 `riscv_raise_exception` 后单步进入 `cpu_exec`，误以为已进入内核 | 区分“登记异常并退出当前 TB”与“主循环投递异常并切换特权级”两个阶段 | 直接使用 `tbreak riscv_cpu_do_interrupt` 跳至投递函数，避免在执行循环内盲目单步 |
| 执行 `p/i $pc` 报错 `Format letter "i" is meaningless in "print" command.` | 指令反汇编属于检查内存的 `x` 命令，而非 `print` 的格式符 | 改用 `x/i $pc` 查看当前指令，返回用户态后用 `x/7i $pc` 确认后续指令序列 |
| 返回用户态后 GDB 显示 `syscall(num=2)`，容易与系统调用号 `18` 混淆 | 结合优化编译的调试信息与 ABI（`a0` 同时承载调用号和返回值）分析，此时 `a0` 已被返回值覆盖 | 将 `2` 与 `hello` 的启动 PID 对照确认其为返回值；调用号 `18` 依据源码与调用链说明，不以返回后的局部变量显示反推入口值 |

#### 7.2 调试收获：从“软件模拟硬件”看系统调用分工

1. **为复杂调试设定明确的“完成判据”**：在双 GDB 环境下容易迷失于单步跟踪。把每阶段目标落到具体可观测的状态——进入内核核对 `priv: 0→1`、`scause = 8`、`sepc` 与入口 PC；返回用户态核对 `priv = 0`、`retpc = 0x8000a4` 以及恢复 QEMU 后客户机实际 `$pc`——能够大幅减少盲目单步。
2. **厘清宿主与客户机的双层执行关系**：宿主机 GDB 停在 QEMU 源码时，客户机并非死锁，而是承载它的“虚拟 CPU 进程”被整体暂停了。明确谁在等待谁，才能在三个终端之间顺畅切换。
3. **直观理解硬件（模拟器）与操作系统的边界**：阅读 QEMU 源码并单步观察后，原本抽象的“硬件自动陷入与返回”变得非常具象——模拟器用普通 C 代码维护 `env->priv`、`mstatus`、`scause`、`sepc` 与 `pc`，但**并不会**替内核保存全部通用寄存器、切换内核栈，也不会自动把 `sepc` 推进到下一条指令。正是模拟器完成的特权级与 CSR 切换，叠加 ucore 在 `SAVE_ALL`/`exception_handler`/`RESTORE_ALL` 中完成的软件现场维护，才共同构成了一次完整的系统调用闭环。
