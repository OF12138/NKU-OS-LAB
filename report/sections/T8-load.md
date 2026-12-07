## Challenge 2：用户程序预加载时机与常用操作系统加载机制对比

**负责人：** 2413074-刘昀皓

**题目描述：**

> 说明该用户程序是何时被预先加载到内存中的？与我们常用操作系统的加载有何区别，原因是什么？

### 1. 用户程序何时被预先加载到内存中

在本实验（Lab 5）中，用户程序**并非在调用 `exec` 时才从磁盘读取，而是在编译链接阶段被静态嵌入内核镜像 `bin/ucore.img` 的数据段，并在 QEMU 模拟器启动复位阶段（CPU 开始执行第一条指令之前）随内核镜像一次性预先加载到物理内存中**。结合仓库构建脚本与内核源码，完整链路可分为以下三个阶段：

#### （1）编译链接期：用户 ELF 作为原始字节流嵌入内核 `.data` 段

首先，`code/Makefile:193-202` 中的 `uprog_ld` 规则将 `code/user/*.c`（如 `exit.c`、`hello.c`、`forktest.c`、`cowtest.c`、`dirtycow.c` 等用户测试程序）与用户态库 `UOBJS`（含入口汇编 `code/user/libs/initcode.S:1-6` 的 `_start` 和 `code/user/libs/umain.c:5-9` 的 `umain`）按照用户链接脚本 `code/tools/user.ld:4-38`（入口 `_start`，起始虚拟地址 `0x800020`）独立编译链接，生成完整的 64 位 RISC-V ELF 可执行文件 `obj/__user_<prog>.out`。

随后，在 `code/Makefile:256-258` 链接生成内核 ELF 文件 `bin/kernel` 时，链接器通过 `--format=binary` 切换输入解析模式：

```makefile
$(V)$(LD) $(LDFLAGS) -T tools/kernel.ld -o $@ $(KOBJS) --format=binary $(USER_BINS) --format=default
```

在 `--format=binary`（等价于 `-b binary`）模式下，GNU `ld` 不再把 `$(USER_BINS)` 当作待重定位合并的目标文件，而是将每个 `obj/__user_<prog>.out`（连同其内部的 `struct elfhdr`、`struct proghdr` 及各段内容）视为一段**不透明的原始字节流**，封装进内核的 `.data` 数据段（对应 `code/tools/kernel.ld:40-43`，位于 `etext` 之后、内核结束符号 `end` 之前），并自动生成三个全局符号：

- `_binary_obj___user_<prog>_out_start`：该用户 ELF 字节流在内核 `.data` 段中的起始虚拟地址；
- `_binary_obj___user_<prog>_out_end`：该字节流的结束虚拟地址；
- `_binary_obj___user_<prog>_out_size`：伪符号，其符号地址数值等于该用户 ELF 文件的字节长度。

配合 `code/Makefile:95` 的 `--gc-sections` 选项与 `code/Makefile:353-354` 的 `build-%` 规则（传入 `-DTESTSTART=_binary_obj___user_<prog>_out_start`），链接器会保留被 `user_main` 实际引用的用户程序二进制段，再经 `code/Makefile:275-276` 的 `objcopy --strip-all -O binary` 生成裸二进制镜像 `bin/ucore.img`。

#### （2）QEMU 启动期：随内核镜像一次性预先载入物理内存 `0x80200000`

执行 `make qemu`（`code/Makefile:316-322`）或自动化评测 `code/tools/grade.sh:315` 时，QEMU 启动命令包含以下加载参数：

```makefile
-device loader,file=bin/ucore.img,addr=0x80200000
```

QEMU 的 `loader` 设备会在**客户机上电初始化阶段（早于 OpenSBI 引导与内核 `kern_entry` 执行）**，直接将宿主机上的 `bin/ucore.img` 完整写入模拟物理内存 `0x80200000` 起始的连续区域。由于用户程序的完整 ELF 文件已经位于 `ucore.img` 的 `.data` 段内，**此时用户程序就已经被预先加载到了物理内存中**。

此后内核进入 `kern_entry`（`code/kern/init/entry.S:89-109`），启动页表通过 1 GiB 大页将物理内存 `[0x80000000, 0xC0000000)` 线性映射至高半区虚拟地址 `[0xFFFFFFFFC0000000, 0xFFFFFFFFFFFFFFFF]`；接着 `pmm_init() -> page_init()`（`code/kern/mm/pmm.c:168-184`）以链接脚本导出的 `end` 符号为界，将包含内核 `.data` 段在内的全部内核镜像物理页保持为 `PG_reserved` 状态，确保预加载的用户 ELF 原始字节常驻内存且不会被物理页分配器分配覆盖。

#### （3）进程执行期：`load_icode` 执行“内存到内存”的解析与段拷贝

当内核线程 `user_main` 调用 `KERNEL_EXECVE` 或 `KERNEL_EXECVE2` 宏（`code/kern/process/proc.c:1000-1012`、`1060-1068`）时，只是将已在内存中的 `_binary_obj___user_<prog>_out_start` 指针与长度交给 `kernel_execve()`（`code/kern/process/proc.c:1026-1054`），经 S 态 `ebreak`（`a7 = 10`）陷入内核并分发至 `do_execve() -> load_icode(binary, size)`（`code/kern/process/proc.c:441-584`）。`load_icode()` 无需发起任何磁盘读取，直接按 `code/libs/elf.h:9-47` 解析内存缓冲区中的 ELF 头和 `ELF_PT_LOAD` 程序段头，登记 VMA 并通过 `pgdir_alloc_page()` **一次性分配映射所有段物理页（不做按需调页）**：每个新页先整页 `memset` 清零，再用 `memcpy` 将代码段和数据段内容**从内核 `.data` 段拷贝到用户虚拟地址空间**（`0x800020` 起），使 `p_memsz > p_filesz` 的 `.bss` 区间自然清零；随后登记 1 MiB 用户栈 VMA `[USTACKTOP - USTACKSIZE, USTACKTOP)` 并预先分配映射栈顶 4 页（`code/kern/process/proc.c:543-546`），最终由 `trapentry.S` 中补齐的 `kernel_execve_ret` 将改写好的 `trapframe` 搬至内核栈顶并经 `__trapret` 执行 `sret` 进入用户态。

---

### 2. 与常用操作系统加载方式的区别

将 Lab 5 的预加载与内存拷贝模式同 Linux 等常用通用操作系统的 `execve` 加载流程对比，核心差异体现在以下四个维度：

| 对比维度 | 本实验 ucore（Lab 5） | 常用通用操作系统（如 Linux） |
| :--- | :--- | :--- |
| **存储位置与预加载时机** | 编译期打包进内核 `.data` 段，QEMU 上电复位时随内核镜像**一次性预先载入物理内存**。 | 独立存储在磁盘/SSD 等外存文件系统中，系统启动时不预加载，运行期调用 `execve` 时才按路径打开文件。 |
| **物理内存分配与装入策略** | **全量急切映射（无按需调页）**：`load_icode()` 在 `exec` 期间一次性分配映射全部程序段物理页与用户栈顶 4 页，立即清零并用 `memcpy` 装入全部段内容。 | **按需分页懒加载（Demand Paging）**：`execve` 仅建立 `vm_area_struct`（VMA）与文件偏移的映射关系，不立即读入正文；待 CPU 访存触发缺页异常（Page Fault）时才按页从磁盘读入页缓存（Page Cache）并建立页表项。 |
| **内存开销与多进程共享** | 存在**双份物理内存占用**（内核 `.data` 段保留的原始 ELF 副本 + 用户进程新分配的物理页副本）；暂不支持直接复用内核中的只读页。 | 只读代码段（`.text`/`.rodata`）直接映射自统一的文件页缓存，多个进程运行同一程序时天然共享同一份物理页；未访问的代码分支永不占用物理内存。 |
| **链接形态与系统扩展性** | 仅支持静态链接（`UOBJS` 直接链入用户 ELF），暂未传递 `argc`/`argv`；每增改一个用户程序都必须重新链接整个内核镜像。 | 原生支持动态链接器（`PT_INTERP` / `ld.so`）按需加载共享库（`.so`），完整构造用户栈参数与环境变量，无需重编内核即可运行任意规模的外部程序。 |

---

### 3. 采用该设计的原因分析

本实验之所以采用“链接期嵌入内核镜像 + 启动期预加载至内存”的设计，主要出于以下三方面工程与教学考量：

1. **实验模块解耦（尚未实现块设备驱动与文件系统）**：在 ucore 递进式实验体系中，VirtIO 磁盘驱动、缓冲区管理、虚拟文件系统（VFS）与 Simple File System（SFS，支持按文件描述符分块读取 ELF 的 `load_icode_read`）被安排在后续文件系统实验（Lab 8）实现。在 Lab 5 阶段内核不具备外存读写能力，利用链接器 `--format=binary` 将用户 ELF 嵌入内核 `.data` 段，能够在零外设依赖的前提下为 `load_icode()` 提供真实完整的 ELF 二进制输入。
2. **聚焦核心教学目标（隔离外存 I/O 与缺页调页复杂度）**：Lab 5 的核心任务是跑通 U/S 特权级双向切换（`ecall`/`sret` 与 `sscratch` 换栈）、系统调用分发、独立用户页表建立以及 `fork`/`exec`/`wait`/`exit` 进程生命周期闭环。若在此阶段同步引入异步磁盘中断、文件页缓存与按需缺页加载，一旦用户程序运行异常将难以快速区分是进程状态机错误还是底层 I/O 链路故障。
3. **适配单镜像快速自动化评测**：评测脚本 `code/tools/grade.sh:340-442` 需要连续构建并运行 `badsegment`、`hello`、`forktest`、`spin` 等 13 个独立用户测例。借助 `-DTEST=<prog>` 编译宏与 `--gc-sections` 死段裁剪，每次评测只需重编 `proc.c` 并重链出包含单个目标用户程序的轻量 `ucore.img`，直接通过 QEMU `-device loader` 启动即可验证，省去了制作、格式化与挂载磁盘镜像文件的额外开销。
