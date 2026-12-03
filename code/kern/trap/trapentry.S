#include <riscv.h>

# 我们把中断入口点设置为这段汇编代码。这段汇编代码把寄存器的数据挪来挪去，进行上下文切换。
# 在RISC-V架构中，Trap是一个总称，指代任何导致控制权从当前执行流转移到陷阱处理程序的事件。Trap分为两类：
# 中断（Interrupt）：异步事件，由外部设备触发，与当前执行的指令无关。例如：定时器中断、磁盘I/O完成中断。
# 异常（Exception）：同步事件，由当前执行的指令触发。例如：访问无效内存地址、执行非法指令、缺页异常，以及执行ecall和ebreak指令。
# 由于中断处理需要进行较高权限的操作，中断处理程序一般处于内核态，或者说，处于"比被打断的程序更高的特权级"。

# ![image](../../../.vscode/image-comment/Screenshot-2026-10-29-094633.png)

    .altmacro
    .align 2
    .macro SAVE_ALL  #定义汇编宏 ， 意思是：“把这段文本命名为 SAVE_ALL，后面遇到这个名字时，展开这些指令
    LOCAL _restore_kernel_sp
    LOCAL _save_context

    # If coming from userspace, preserve the user stack pointer and load
    # the kernel stack pointer. If we came from the kernel, sscratch
    # will contain 0, and we should continue on the current stack.
    # 【lab5】sscratch 的约定：在用户态运行时，sscratch 存着该进程内核栈的栈顶（由 RESTORE_ALL 返回用户态前写入）；
    # 在内核态运行时 sscratch 为 0。csrrw 交换 sp 与 sscratch 后：
    #   sp != 0：来自用户态，sp 已经换成内核栈，sscratch 里是用户栈指针；
    #   sp == 0：来自内核态，从 sscratch 把原来的 sp 换回来，继续用当前内核栈。
    csrrw sp, sscratch, sp
    bnez sp, _save_context

_restore_kernel_sp:
    csrr sp, sscratch
_save_context:
    addi sp, sp, -36 * REGBYTES
#REGBYTES是riscv.h定义的常量，表示一个寄存器占据几个字节
    #让栈顶指针向低地址空间延伸 36个寄存器的空间，可以放下一个trapFrame结构体。
    #除了32个通用寄存器，我们还要保存4个和中断有关的CSR

#依次保存32个通用寄存器。但栈顶指针需要特殊处理。
    #因为我们想在trapFrame里保存进入 Trap 之前的 sp（用户栈或原内核栈），它此刻在 sscratch 里

    # save x registers（x2 即 sp 在后面经 sscratch 单独存到 2 号槽位）
    STORE x0, 0*REGBYTES(sp)
    STORE x1, 1*REGBYTES(sp)
    STORE x3, 3*REGBYTES(sp)
    STORE x4, 4*REGBYTES(sp)
    STORE x5, 5*REGBYTES(sp)
    STORE x6, 6*REGBYTES(sp)
    STORE x7, 7*REGBYTES(sp)
    STORE x8, 8*REGBYTES(sp)
    STORE x9, 9*REGBYTES(sp)
    STORE x10, 10*REGBYTES(sp)
    STORE x11, 11*REGBYTES(sp)
    STORE x12, 12*REGBYTES(sp)
    STORE x13, 13*REGBYTES(sp)
    STORE x14, 14*REGBYTES(sp)
    STORE x15, 15*REGBYTES(sp)
    STORE x16, 16*REGBYTES(sp)
    STORE x17, 17*REGBYTES(sp)
    STORE x18, 18*REGBYTES(sp)
    STORE x19, 19*REGBYTES(sp)
    STORE x20, 20*REGBYTES(sp)
    STORE x21, 21*REGBYTES(sp)
    STORE x22, 22*REGBYTES(sp)
    STORE x23, 23*REGBYTES(sp)
    STORE x24, 24*REGBYTES(sp)
    STORE x25, 25*REGBYTES(sp)
    STORE x26, 26*REGBYTES(sp)
    STORE x27, 27*REGBYTES(sp)
    STORE x28, 28*REGBYTES(sp)
    STORE x29, 29*REGBYTES(sp)
    STORE x30, 30*REGBYTES(sp)
    STORE x31, 31*REGBYTES(sp)

    # get sr, epc, tval, cause
    # Set sscratch register to 0, so that if a recursive exception
    # occurs, the exception vector knows it came from the kernel
    # RISCV不能直接从CSR写到内存, 需要csrr把CSR读取到通用寄存器，再从通用寄存器STORE到内存

# 语法： 实际上都是伪指令
# csrr rd, csr 是 CSR Read:把 CSR 的值读进通用寄存器 rd。
# csrw csr, rs 是 CSR Write:把通用寄存器 rs 的值写进 CSR。

    csrrw s0, sscratch, x0 # 取出 Trap 前的 sp，同时把 sscratch 清零：表示“现在在内核态”，内核中再次 Trap 时就不会换栈
    csrr s1, sstatus #存 S 态相关的 CPU 状态
    csrr s2, sepc
    csrr s3, 0x143 # 0x143 是 stval（旧名 sbadaddr）的 CSR 编号：与异常有关的地址或信息，例如缺页时可记录出错的虚拟地址
    csrr s4, scause

    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm #汇编宏定义结束



# ====================================================================


    .macro RESTORE_ALL
    #lab3：填写你在lab3中实现的代码，并进行修改补充
    #lab3 function1 2411264
    # 【lab5 修改】lab3/lab4 的 RESTORE_ALL 只会返回内核态。lab5 有了用户进程，sret 可能回到 U 态，
    # 这时要为下一次 Trap 准备好内核栈：把 sscratch 设为“本进程内核栈弹掉 trapframe 之后的栈顶”，
    # SAVE_ALL 看到 sscratch != 0 就知道来自用户态，并换到这个栈上。返回 S 态时 sscratch 保持 0（SAVE_ALL 已清零）。
    LOCAL _save_kernel_sp
    LOCAL _restore_context

    # 先用 s1、s2 作中转取出 sstatus 和 sepc（sret 依据它们返回），s1、s2 本身随后再恢复
    # 中转是因为 CSR 特殊，这些指令的操作数一边是 CSR,另一边只能是通用寄存器(或 5 位立即数)
    LOAD s1, 32*REGBYTES(sp)
    LOAD s2, 33*REGBYTES(sp)

    # sstatus.SPP 记录 Trap 前的特权级：1 表示来自 S 态，sret 后仍回 S 态，不需要设置 sscratch
    andi s0, s1, SSTATUS_SPP
    bnez s0, _restore_context

_save_kernel_sp:
    # 要回到 U 态：sp + 36*REGBYTES 就是本进程内核栈在这个 trapframe 之上的位置，存进 sscratch
    addi s0, sp, 36 * REGBYTES
    csrw sscratch, s0
_restore_context:
    csrw sstatus, s1
    csrw sepc, s2
# sstatus 和 sepc 必须写回,sret 要用它们:
# sepc 决定返回到哪,
# sstatus 里的 SPP/SPIE 决定返回的特权级和中断使能。
# scause 和 stval 不用写回。它们是硬件在 trap 发生时填的"事故报告",只给 trap() 看。sret 不读它们,下次 trap 时硬件会重新填。

    # 按 SAVE_ALL 的布局恢复通用寄存器，x0 恒为 0 不用恢复
    LOAD x1, 1*REGBYTES(sp)
    LOAD x3, 3*REGBYTES(sp)
    LOAD x4, 4*REGBYTES(sp)
    LOAD x5, 5*REGBYTES(sp)
    LOAD x6, 6*REGBYTES(sp)
    LOAD x7, 7*REGBYTES(sp)
    LOAD x8, 8*REGBYTES(sp)
    LOAD x9, 9*REGBYTES(sp)
    LOAD x10, 10*REGBYTES(sp)
    LOAD x11, 11*REGBYTES(sp)
    LOAD x12, 12*REGBYTES(sp)
    LOAD x13, 13*REGBYTES(sp)
    LOAD x14, 14*REGBYTES(sp)
    LOAD x15, 15*REGBYTES(sp)
    LOAD x16, 16*REGBYTES(sp)
    LOAD x17, 17*REGBYTES(sp)
    LOAD x18, 18*REGBYTES(sp)
    LOAD x19, 19*REGBYTES(sp)
    LOAD x20, 20*REGBYTES(sp)
    LOAD x21, 21*REGBYTES(sp)
    LOAD x22, 22*REGBYTES(sp)
    LOAD x23, 23*REGBYTES(sp)
    LOAD x24, 24*REGBYTES(sp)
    LOAD x25, 25*REGBYTES(sp)
    LOAD x26, 26*REGBYTES(sp)
    LOAD x27, 27*REGBYTES(sp)
    LOAD x28, 28*REGBYTES(sp)
    LOAD x29, 29*REGBYTES(sp)
    LOAD x30, 30*REGBYTES(sp)
    LOAD x31, 31*REGBYTES(sp)

    # sp 最后恢复：2 号槽位存的是 Trap 前的 sp（回 U 态时是用户栈），
    # 一旦恢复，sp 就不再指向 Trap frame，之后不能再从帧里取数据
    LOAD x2, 2*REGBYTES(sp)
    .endm


# ===========================================================================


    .globl __alltraps
__alltraps:
    SAVE_ALL

    #lab3:填写你在lab3中实现的代码
    #lab3 function1 2411264
    # 此时 sp 指向 Trap frame 的起始地址；按调用约定第一个参数放在 a0
    move  a0, sp  #第一个参数 = 当前 Trap frame 的地址
    jal trap #就是调用 trap.c 中的 trap()
    #trap.c 里的 void trap(struct trapframe *tf) 编译后会导出同名全局符号 trap(C 语言不改名,C++ 才会)。链接时链接器把这两个 trap 对上并填好跳转偏移。
    # sp should be the same as before "jal trap"



    .globl __trapret
__trapret:
    RESTORE_ALL
    # return from supervisor call
    sret #这是一条特权指令，用于从S模式返回；返回到 U 态还是 S 态由 sstatus.SPP 决定



    .globl forkrets
forkrets:
    # set stack to this new process's trapframe
    move sp, a0
    j __trapret



    # 【lab5 新增，T2 2411264】kernel_execve_ret(struct trapframe *tf, uintptr_t kstacktop)
    # kernel_execve 用 ebreak 陷入内核，这次 trap 的 trapframe 压在内核线程当时的栈中间；
    # do_execve/load_icode 已把它改成“回到用户程序入口”的内容。这里把它整体搬到本进程内核栈的最顶端，
    # 再走 __trapret：RESTORE_ALL 看到 SPP=0，会把 sscratch 设为 kstacktop，以后用户态 trap 从栈顶开始用，
    # kernel_execve 之前的那些内核栈帧（再也不会返回）也就一并丢弃了。
    # 目标地址比源地址高、两块区域可能重叠，所以从高地址（第 35 个字）往低地址复制。
    .globl kernel_execve_ret
kernel_execve_ret:
    # 参数（C 调用约定）：a0 = 源 trapframe 的地址（ebreak 那次 trap 压在栈中间的那个），a1 = 本进程内核栈的栈顶
    addi a1, a1, -36*REGBYTES   # a1 = 栈顶下方放 trapframe 的位置（trapframe 共 36 个字：32 个通用寄存器 + status/epc/tval/cause）
    li t0, 35*REGBYTES          # t0 = 当前要复制的字的偏移，从最后一个字（第 35 个）开始
1:                              # 数字标号 1：循环开头（"bgez t0, 1b" 的 b 表示向后跳到最近的标号 1）
    add t1, a0, t0              # t1 = 源地址 + 偏移
    LOAD t2, 0(t1)              # 从源 trapframe 读一个字
    add t1, a1, t0              # t1 = 目标地址 + 偏移
    STORE t2, 0(t1)             # 写到栈顶的新位置
    addi t0, t0, -REGBYTES      # 偏移减一个字：往低地址方向走
    bgez t0, 1b                 # 偏移 >= 0 就继续，减到负数说明 36 个字都复制完了
    move sp, a1                 # sp 指向搬好的 trapframe：之后 __trapret 从 sp 取寄存器
    j __trapret                 # 走正常的 trap 返回路径：RESTORE_ALL（会设置 sscratch）+ sret，进入用户态





# about 函数传参（RISCV)
# RISC-V 普通整数/指针参数使用 a0～a7
# ![image](../../../.vscode/image-comment/Screenshot-2026-10-29-113738.png)
