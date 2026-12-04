## T6 分支任务最终提示词：双 GDB 调试 getpid 与异常返回

以下按本次实际完成的调试整理，用于复现与分析；不将其描述成最初逐字输入的提示词。

```text
[PROMPT]
任务：在 Lab5 的 WSL、QEMU 4.1.1 双 GDB 环境中，以 hello 用户程序的
getpid 为对象，指导观察 ecall 进入内核及 sret 返回用户态，并整理报告。
操作要求：终端 1 运行 make debug，终端 2 的普通 GDB 附加 QEMU，
终端 3 的 RISC-V GDB 用 make gdb 调试 ucore。先读取仓库真实代码，
每一步明确终端、命令、预期值和停止条件；命令简洁，不修改内核与评测脚本。
输出要求：写入 report/sections/T6-gdb-ecall.md，图片引用 report/images/
已有的 T6-priv-change.png、T6-sret.png；区分截图实测与源码分析。

[RELY]
仓库现有上下文（代码中的说明注释省略）：
code/libs/unistd.h：
#define SYS_getpid          18

code/user/libs/ulib.c：
int getpid(void) {return sys_getpid();}

code/user/libs/syscall.c：
int sys_getpid(void) {return syscall(SYS_getpid);}

code/kern/trap/trapentry.S：
    .globl __trapret
__trapret:
    RESTORE_ALL
    sret

QEMU 4.1.1 需阅读的接口：
void QEMU_NORETURN riscv_raise_exception(CPURISCVState *env,
                                       uint32_t exception, uintptr_t pc);
void riscv_cpu_do_interrupt(CPUState *cs);
target_ulong helper_sret(CPURISCVState *env, target_ulong cpu_pc_deb);

调试材料：
- 当前默认 exit 用户程序未调用 getpid；hello 程序调用了 getpid。
- ECALL 截图：ecall 地址 0x8000a0，priv 从 0 变为 1，scause=8，
  sepc=0x8000a0，进入内核后的 pc=0xffffffffc0200f14。
- SRET 截图：sret 地址 0xffffffffc0200fda，执行前 a0=2；helper 返回前
  priv=0、retpc=0x8000a4；客户机单步后 pc=0x8000a4，当前指令 sd a0,28(sp)。
- 启动输出 hello 的 pid=2；截图未保留 ecall 入口 a0=18 的读数。

[GUARANTEE]
必须回答并交付：
1. 如何选择 hello、加载用户符号、停在 getpid 的 ecall 尚未执行的位置。
2. riscv_raise_exception 与 riscv_cpu_do_interrupt 各自完成什么，
   怎样验证 U→S、异常原因、保存地址和入口 PC。
3. ucore 如何推进 tf->epc、分发 getpid、写回返回值及恢复寄存器。
4. 如何停在 sret、跟踪 helper_sret，验证 S→U 和实际返回的 PC。
5. TCG 指令翻译的阶段、TB 缓存与 helper 的作用；与 Lab2 MMU 地址翻译的关系。
6. 根据真实对话与截图记录问题、原因、调整和大模型协作过程。

[SPECIFICATION]
Pre-Condition：能启动带调试符号的 QEMU 4.1.1，能编译 hello 并连接双 GDB；
调试时以实际 ELF、源码行号、反汇编和截图为准。
Post-Condition：报告解释一次 getpid 的完整往返，包含两张截图、观察值表、
关键源码流程、TCG 分析和真实迭代记录；文档中的图片链接有效。
Case 1：尚未选择 hello 时，先 make build-hello，再 make debug，重新连接双 GDB。
Case 2：客户机停在 ecall 后，先暂停宿主机 QEMU，设置异常断点并继续，
        再在客户机执行 si；用一次性断点避免持续干扰后续指令。
Case 3：进入内核的完成条件是 priv=1、scause=8、sepc 为 ecall 地址、pc 指向异常入口。
Case 4：helper_sret 停在 return retpc 前只能证明恢复状态和返回目标；
        还须恢复 QEMU，等客户机 si 完成，确认 pc 等于原 ecall 地址加 4。
Case 5：局部变量显示 syscall(num=2) 时，不据此倒推入口调用号；
        说明 a0 返回值与优化调试信息的区别，不伪造入口寄存器值。
Requirements：逐条输入 GDB 命令；反汇编用 x/i，不用 p/i；
按 QEMU 4.1.1 源码解释 SPIE 清零，不混用其他版本的行为；
未实际截获 trans_ecall/trans_sret 时，将翻译阶段标明为源码阅读；
引用课程指导书和 QEMU v4.1.1 官方源码，禁止虚构额外测试或截图。
```
