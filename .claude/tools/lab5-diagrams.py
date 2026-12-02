# 绘制 lab5 报告中的图：黑白、直角矩形、传统工科风格（matplotlib）
# 输出到 report/images/：T2-first-user.png（第一个用户进程的创建与进入用户态）、T3-fork-copy.png（fork 复制地址空间）
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, Polygon, FancyArrowPatch
from pathlib import Path

plt.rcParams["font.family"] = ["Times New Roman", "SimSun"]
OUT = Path(__file__).resolve().parents[2] / "report" / "images"
LW, FS = 1.0, 10.5
MONO = ["Consolas", "SimSun"]  # 代码和地址用 Consolas，其中的中文回落到宋体


class Fig:  # 与 lab4-diagrams.py 中的同名类相同
    def __init__(self, w, h):
        self.fig = plt.figure(figsize=(w, h), dpi=200)
        self.ax = self.fig.add_axes([0, 0, 1, 1])
        self.ax.set_xlim(0, w)
        self.ax.set_ylim(0, h)
        self.ax.axis("off")

    def text(self, x, y, s, size=FS, ha="center", va="center", mono=False, bg=False, rotation=0):
        kw = dict(ha=ha, va=va, fontsize=size, linespacing=1.5, rotation=rotation)
        if mono:
            kw["fontfamily"] = MONO
        if bg:
            kw["bbox"] = dict(boxstyle="square,pad=0.12", facecolor="white", edgecolor="none")
        self.ax.text(x, y, s, **kw)

    def box(self, x, y, w, h, s="", size=FS, mono=False, ha="center", lw=LW, dashed=False):
        self.ax.add_patch(Rectangle((x, y), w, h, facecolor="white", edgecolor="black",
                                    linewidth=lw, joinstyle="miter", linestyle="--" if dashed else "-"))
        if s:
            tx = x + w / 2 if ha == "center" else x + 0.15
            self.text(tx, y + h / 2, s, size, ha=ha, mono=mono)

    def line(self, pts, arrow=True, dashed=False):
        """折线，pts 为 [(x, y), ...]；arrow 为 True 时最后一段带箭头"""
        ls = "--" if dashed else "-"
        for (x1, y1), (x2, y2) in zip(pts[:-2], pts[1:-1]):
            self.ax.plot([x1, x2], [y1, y2], color="black", linewidth=LW, linestyle=ls,
                         solid_joinstyle="miter")
        (x1, y1), (x2, y2) = pts[-2], pts[-1]
        if arrow:
            self.ax.add_patch(FancyArrowPatch((x1, y1), (x2, y2), arrowstyle="-|>", mutation_scale=12,
                                              linewidth=LW, color="black", linestyle=ls,
                                              shrinkA=0, shrinkB=0))
        else:
            self.ax.plot([x1, x2], [y1, y2], color="black", linewidth=LW, linestyle=ls)

    def save(self, name):
        self.fig.savefig(OUT / name, facecolor="white")
        plt.close(self.fig)
        print("saved", name)


def chain(f, x, w, top, h, gap, steps, size=9.5):
    """竖直排列的一串步骤框，相邻框之间画向下的箭头；返回每个框的 (y, h)"""
    ys = []
    for i, s in enumerate(steps):
        y = top - h - i * (h + gap)
        f.box(x, y, w, h, s, size, mono=True)
        if i:
            f.line([(x + w / 2, y + h + gap), (x + w / 2, y + h)])
        ys.append(y)
    return ys


# ---------------- T2：第一个用户进程的创建与进入用户态 ----------------
def first_user():
    f = Fig(13.4, 9.0)
    # 左列：内核线程阶段
    LX, LW_ = 0.3, 3.7
    f.text(LX + LW_ / 2, 8.7, "内核线程阶段（S 态）", 10.5)
    chain(f, LX, LW_, 8.45, 0.72, 0.2, [
        "initproc：init_main()\n记录空闲页数",
        "kernel_thread(user_main)\n→ do_fork（CLONE_VM）",
        "do_wait(0) 循环\n睡眠等待子进程退出",
        "user_main（pid 2）\nKERNEL_EXECVE(程序名)",
        "kernel_execve：a0=SYS_exec\na1~a4=参数，a7=10，ebreak",
    ])
    # 中列：trap 内部
    MX, MW = 4.75, 4.0
    f.text(MX + MW / 2, 8.7, "ebreak 陷入后（仍在 S 态）", 10.5)
    ys = chain(f, MX, MW, 8.45, 0.72, 0.2, [
        "__alltraps：SAVE_ALL\nsscratch=0，留在当前内核栈",
        "exception_handler\nBREAKPOINT 且 a7==10：epc += 4",
        "syscall() → sys_exec\n→ do_execve(name, len, ...)",
        "回收旧 mm（内核线程为空）\n→ load_icode(binary, size)",
        "kernel_execve_ret(tf, 栈顶)\n把 tf 搬到内核栈顶",
        "__trapret：RESTORE_ALL\nSPP=0 → sscratch = 栈顶",
        "sret → epc = e_entry\n进入 U 态，SIE ← SPIE = 1",
    ])
    # 左列最后一框 → 中列第一框
    f.line([(LX + LW_, 8.45 - 0.72 - 4 * 0.92 + 0.36), (LX + LW_ + 0.35, 8.45 - 0.72 - 4 * 0.92 + 0.36),
            (LX + LW_ + 0.35, ys[0] + 0.36), (MX, ys[0] + 0.36)])
    # 左列：user_main 指向用户程序
    f.box(LX, 0.35, LW_, 1.05, "用户程序 _start → umain\n→ main()（U 态）\n退出时 exit → do_exit", 9.5, mono=True)
    f.line([(MX, ys[6] + 0.36), (LX + LW_ / 2, ys[6] + 0.36), (LX + LW_ / 2, 1.4)])
    # 右列：load_icode 建立的用户地址空间与 trapframe
    RX, RW = 9.55, 3.55
    f.text(RX + RW / 2, 8.7, "load_icode 的结果", 10.5)
    f.box(RX, 6.15, RW, 2.3, "", 9.5)
    f.text(RX + RW / 2, 8.15, "新 mm 与页表", 10)
    for i, s in enumerate(["mm_create + setup_pgdir", "（复制内核页表）", "每个 LOAD 段：mm_map +",
                           "逐页分配、清零、复制文件内容", "lsatp(新页表)"]):
        f.text(RX + RW / 2, 7.75 - i * 0.33, s, 9.5, mono=True)
    # 用户地址空间
    f.text(RX + RW / 2, 5.8, "用户地址空间", 10)
    segs = [("用户栈（vma 1 MiB，\n先映射顶部 4 页）", 0.9), ("未映射", 0.75), (".data / .bss（RW）", 0.6),
            (".text / .rodata（RX）", 0.6)]
    y = 5.5
    addr = ["0x80000000 = USTACKTOP", "", "", "0x00800020 = 入口附近"]
    for (s, h), a in zip(segs, addr):
        y -= h
        f.box(RX, y, RW, h, s, 9.5, mono=True, dashed=(s == "未映射"))
    f.text(RX + RW, 5.62, "USTACKTOP 0x80000000", 9, ha="right", mono=True)
    f.text(RX + RW, y - 0.15, "UTEXT 0x00800000", 9, ha="right", mono=True)
    # trapframe
    f.box(RX, 0.35, RW, 1.75, "", 9.5)
    f.text(RX + RW / 2, 1.85, "改写后的 trapframe", 10)
    for i, s in enumerate(["gpr.sp = USTACKTOP", "epc = elf->e_entry", "status：SPP=0，SPIE=1，SIE=0", "其余寄存器为 0"]):
        f.text(RX + RW / 2, 1.5 - i * 0.3, s, 9.5, mono=True)
    # 中列 load_icode 框 → 右列
    f.line([(MX + MW, ys[3] + 0.36), (RX - 0.25, ys[3] + 0.36), (RX - 0.25, 7.3), (RX, 7.3)])
    f.line([(RX - 0.25, ys[3] + 0.36), (RX - 0.25, 1.2), (RX, 1.2)])
    f.save("T2-first-user.png")


# ---------------- T3：fork 复制用户进程 ----------------
def fork_copy():
    f = Fig(13.4, 8.2)
    # 左列：调用链
    LX, LW_ = 0.3, 4.3
    f.text(LX + LW_ / 2, 7.9, "fork 的内核路径", 10.5)
    ys = chain(f, LX, LW_, 7.65, 0.7, 0.18, [
        "父进程 fork() → ecall\nSYS_fork，trap 保存 tf",
        "sys_fork：stack = tf->gpr.sp\ndo_fork(0, stack, tf)",
        "alloc_proc，parent = current\nsetup_kstack（2 页内核栈）",
        "copy_mm：mm_create、setup_pgdir\nlock_mm → dup_mmap → unlock",
        "copy_thread：复制 tf，a0 = 0\nsp = 父进程的用户栈指针",
        "关中断：get_pid、hash_proc\nset_links（父子、兄弟链）",
        "wakeup_proc(子) → 返回子 pid\n父进程从 ecall 后得到 pid",
        "子进程首次被调度：forkret\n→ __trapret → sret，得到 0",
    ])
    # 右侧：dup_mmap / copy_range 示意
    PX, CX, W = 5.6, 9.6, 3.5
    f.text(PX + W / 2, 7.9, "父进程 mm", 10.5)
    f.text(CX + W / 2, 7.9, "子进程 mm（新建）", 10.5)
    names = ["vma：用户栈 RW", "vma：.data/.bss RW", "vma：.text RX"]
    for i, s in enumerate(names):
        y = 7.0 - i * 0.65
        f.box(PX, y, W, 0.5, s, 9.5, mono=True)
        f.box(CX, y, W, 0.5, s, 9.5, mono=True)
        f.line([(PX + W, y + 0.25), (CX, y + 0.25)])
    f.text((PX + CX + W) / 2, 5.45, "① dup_mmap：对父进程每个 vma 用 vma_create + insert_vma_struct 建一份相同的 vma", 9)
    # 页表与物理页
    f.box(PX, 3.5, W, 1.5, "", 9.5)
    f.text(PX + W / 2, 4.7, "父页表 from", 10)
    f.text(PX + W / 2, 4.25, "va → 物理页 P", 9.5, mono=True)
    f.text(PX + W / 2, 3.85, "PTE：U|R|W|V", 9.5, mono=True)
    f.box(CX, 3.5, W, 1.5, "", 9.5)
    f.text(CX + W / 2, 4.7, "子页表 to", 10)
    f.text(CX + W / 2, 4.25, "同一 va → 新物理页 P'", 9.5, mono=True)
    f.text(CX + W / 2, 3.85, "PTE：相同的用户权限位", 9.5, mono=True)
    f.line([(PX + W, 4.25), (CX, 4.25)], dashed=True)
    f.text((PX + CX + W) / 2, 3.2, "② copy_range：逐页 get_pte，在子页表中建立同一 va 的 PTE", 9)
    f.box(PX, 1.6, W, 0.9, "物理页 P（父进程的数据）", 9.5, mono=True)
    f.box(CX, 1.6, W, 0.9, "物理页 P'（alloc_page）", 9.5, mono=True)
    f.line([(PX + W / 2, 3.5), (PX + W / 2, 2.5)])
    f.line([(CX + W / 2, 3.5), (CX + W / 2, 2.5)])
    f.line([(PX + W, 2.05), (CX, 2.05)])
    f.text((PX + CX + W) / 2, 1.3, "③ memcpy 整页复制内容", 9)
    f.text((PX + CX + W) / 2, 0.55, "copy_range(to, from, start, end, share=0) 对每个 vma 调用；"
           "\n父页表中没有页表的整段（get_pte 返回 NULL）按 PTSIZE 跳过，无效 PTE 跳过；"
           "\n有效 PTE：分配新页、复制内容、page_insert 以相同权限映射（引用计数 +1）。", 9, ha="center")
    f.save("T3-fork-copy.png")


first_user()
fork_copy()
