# 绘制 lab6 报告中的结构图与流程图：黑白、直角矩形、传统工科风格（matplotlib）
# 用法：python lab6-diagrams.py [图名 ...]，不给参数时全部重画；输出到 report/images/
import sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, Polygon, FancyArrowPatch
from pathlib import Path

plt.rcParams["font.family"] = ["Times New Roman", "SimSun"]
OUT = Path(__file__).resolve().parents[2] / "report" / "images"
LW, FS = 1.0, 10.5
MONO = ["Consolas", "SimSun"]  # 代码用 Consolas，其中的中文回落到宋体


class Fig:  # 与 lab2-diagrams.py 相同
    def __init__(self, w, h):
        self.fig = plt.figure(figsize=(w, h), dpi=200)
        self.ax = self.fig.add_axes([0, 0, 1, 1])
        self.ax.set_xlim(0, w)
        self.ax.set_ylim(0, h)
        self.ax.axis("off")

    def text(self, x, y, s, size=FS, ha="center", va="center", mono=False, bg=False):
        kw = dict(ha=ha, va=va, fontsize=size, linespacing=1.5)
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

    def diamond(self, cx, cy, w, h, s, size=FS, mono=False):
        self.ax.add_patch(Polygon([(cx - w / 2, cy), (cx, cy + h / 2), (cx + w / 2, cy), (cx, cy - h / 2)],
                                  closed=True, facecolor="white", edgecolor="black", linewidth=LW,
                                  joinstyle="miter"))
        self.text(cx, cy, s, size, mono=mono)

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


# ---------------- T2：RR 运行队列（带头结点的双向循环链表） ----------------
def rr_queue():
    f = Fig(10.4, 3.7)
    W, H, Y = 1.55, 0.9, 1.6
    labels = ["rq->run_list\n（头结点）", "进程 P1\nrun_link", "进程 P2\nrun_link", "进程 P3\nrun_link", "进程 P4\nrun_link"]
    xs = [0.35 + i * 2.05 for i in range(5)]
    for x, s in zip(xs, labels):
        f.box(x, Y, W, H, s, size=10, mono=False)
    # 相邻节点之间的 next（上）与 prev（下）
    for a, b in zip(xs[:-1], xs[1:]):
        f.line([(a + W, Y + 0.65), (b, Y + 0.65)])
        f.line([(b, Y + 0.25), (a + W, Y + 0.25)])
    # 首尾相接的回环：上方是 P4->next 指回头结点，下方是头结点->prev 指向 P4
    top, bot = Y + H + 0.45, Y - 0.45
    f.line([(xs[-1] + W / 2, Y + H), (xs[-1] + W / 2, top), (xs[0] + W / 2, top), (xs[0] + W / 2, Y + H)])
    f.text((xs[0] + xs[-1] + W) / 2, top + 0.2, "next", 9.5, mono=True)
    f.line([(xs[0] + W / 2, Y), (xs[0] + W / 2, bot), (xs[-1] + W / 2, bot), (xs[-1] + W / 2, Y)])
    f.text((xs[0] + xs[-1] + W) / 2, bot - 0.2, "prev", 9.5, mono=True)
    # 说明：队首与队尾
    f.text(xs[1] + W / 2, Y - 0.95, "队首：list_next(&rq->run_list)\nRR_pick_next 选它", 9.5, mono=True)
    f.text(xs[-1] + W / 2 - 0.6, Y - 0.95, "队尾：list_prev(&rq->run_list)\nRR_enqueue 用 list_add_before\n(&rq->run_list, ...) 插到这里", 9.5, mono=True)
    f.text(xs[0] + W / 2, Y - 0.95, "proc_num = 4", 9.5, mono=True)
    f.save("T2-rr-queue.png")


# ---------------- T5：各调度算法在 schedbench 两个场景下的指标对比（数据为实测，单位 tick） ----------------
def sched_compare():
    algos = ["FIFO", "SJF", "SRTF", "RR", "PRIO", "MLFQ", "Stride"]
    data = {  # 场景: [(平均周转, 平均等待, 平均响应), ...]，顺序同 algos
        "场景 1：5 个作业同时到达": [(65.6, 47.2, 47.2), (37.6, 19.2, 19.2), (37.6, 19.2, 19.2), (57.6, 39.2, 9.8),
                          (64.2, 45.8, 45.8), (61.6, 43.2, 4.0), (59.4, 41.0, 9.4)],
        "场景 2：作业先后到达": [(55.6, 37.2, 37.2), (49.2, 30.8, 30.8), (33.6, 15.2, 1.6), (52.6, 34.2, 6.4),
                        (58.0, 39.6, 31.6), (58.0, 39.6, 0.0), (54.4, 36.0, 3.6)],
    }
    metrics = ["平均周转时间", "平均等待时间", "平均响应时间"]
    styles = [dict(facecolor="white", hatch=""), dict(facecolor="white", hatch="////"), dict(facecolor="black", hatch="")]
    fig, axes = plt.subplots(1, 2, figsize=(11, 3.9), dpi=200, sharey=True)
    bw = 0.27
    for ax, (title, rows) in zip(axes, data.items()):
        for k in range(3):
            xs = [i + (k - 1) * bw for i in range(len(algos))]
            vals = [r[k] for r in rows]
            ax.bar(xs, vals, bw, edgecolor="black", linewidth=0.8, label=metrics[k], **styles[k])
            for x, v in zip(xs, vals):
                ax.text(x, v + 0.8, f"{v:g}", ha="center", va="bottom", fontsize=6.5, rotation=90)
        ax.set_xticks(range(len(algos)))
        ax.set_xticklabels(algos, fontsize=10)
        ax.set_title(title, fontsize=11)
        ax.set_ylim(0, 80)
        ax.tick_params(direction="in")
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
    axes[0].set_ylabel("时间（tick，1 tick = 10 ms）", fontsize=10)
    axes[1].legend(fontsize=9, frameon=False, loc="upper right")
    fig.tight_layout()
    fig.savefig(OUT / "T5-sched-compare.png", facecolor="white")
    plt.close(fig)
    print("saved T5-sched-compare.png")


# ---------------- T4：进程调度流程（时钟中断 → proc_tick → need_resched → schedule → 调度类接口） ----------------
def sched_flow():
    f = Fig(13.0, 14.3)
    f.ax.set_ylim(2.3, 16.6)  # 内容的纵向范围是 2.3～16.6，画布高度与之一致，裁掉底部空白
    S = 9.5  # 字号
    BH = 0.78  # 两行文字的框高
    DW, DH = 3.7, 1.05  # 菱形
    # 左列：时钟中断路径
    LX, LW_ = 0.5, 4.9
    lc = LX + LW_ / 2

    def lbox(y, s, h=BH):
        f.box(LX, y - h / 2, LW_, h, s, S)

    f.text(lc, 15.95, "（a）时钟中断路径", 10.5)
    lbox(15.2, "时钟中断（每 10 ms 一次）\ntrap() → interrupt_handler()")
    lbox(14.0, "IRQ_S_TIMER：clock_set_next_event()；ticks++")
    f.diamond(lc, 12.75, DW, DH, "current != NULL ?", S)
    lbox(11.05, "sched_class_proc_tick(current)\nidleproc：直接置 need_resched = 1\n其他：sched_class->proc_tick(rq, current)\nRR/Stride：time_slice--，减到 0 置 need_resched = 1", 1.55)
    f.diamond(lc, 9.0, DW + 0.5, DH + 0.15, "trap() 返回前：来自用户态\n且 need_resched == 1 ?", S)
    lbox(7.55, "恢复 trapframe，sret 回到原进程继续运行")
    # 左列连线
    f.line([(lc, 15.2 - BH / 2), (lc, 14.0 + BH / 2)])
    f.line([(lc, 14.0 - BH / 2), (lc, 12.75 + DH / 2)])
    f.line([(lc, 12.75 - DH / 2), (lc, 11.05 + 1.55 / 2)])
    f.text(lc + 0.2, 12.05, "是", S, ha="left")
    f.line([(lc, 11.05 - 1.55 / 2), (lc, 9.0 + (DH + 0.15) / 2)])
    ym = 11.05 - 1.55 / 2 - 0.3  # “否”分支并入的位置
    f.line([(lc - DW / 2, 12.75), (0.22, 12.75), (0.22, ym), (lc, ym)])
    f.text(0.45, 12.95, "否", S)
    f.line([(lc, 9.0 - (DH + 0.15) / 2), (lc, 7.55 + BH / 2)])
    f.text(lc + 0.2, 8.2, "否", S, ha="left")
    # 左列底部：另一个入队入口
    f.box(LX, 4.2, LW_, 1.9, "", S, dashed=True)
    f.text(lc, 5.15, "运行队列的另一个入口：wakeup_proc(proc)\n（do_fork 创建新进程、唤醒睡眠的进程）\nstate = PROC_RUNNABLE；\nproc != current 时 sched_class->enqueue(rq, proc)", S)

    # 右列：schedule()
    RX, RW = 6.4, 4.4
    rc = RX + RW / 2

    def rbox(y, s, h=BH):
        f.box(RX, y - h / 2, RW, h, s, S)

    f.text(rc, 15.95, "（b）schedule() 与调度类接口", 10.5)
    rbox(15.2, "其他调用 schedule() 的地方：cpu_idle 循环、\ndo_wait 睡眠、do_exit、do_yield 等")
    rbox(14.0, "schedule()：关中断；\ncurrent->need_resched = 0")
    f.diamond(rc, 12.75, DW, DH, "current->state ==\nPROC_RUNNABLE ?", S)
    rbox(11.5, "sched_class->enqueue(rq, current)\n当前进程放回运行队列")
    rbox(10.35, "next = sched_class->pick_next(rq)\n按算法选出下一个进程（不摘下）")
    f.diamond(rc, 9.1, DW, DH, "next != NULL ?", S)
    rbox(7.85, "sched_class->dequeue(rq, next)\n把选中的进程从队列中取出")
    f.box(11.15, 9.1 - BH / 2, 1.6, BH, "next =\nidleproc", S)
    rbox(6.75, "next->runs++", 0.55)
    f.diamond(rc, 5.6, DW, DH, "next != current ?", S)
    rbox(4.3, "proc_run(next)：切换 satp 页表，\nswitch_to 保存/恢复上下文")
    rbox(3.0, "开中断；从 next 上次让出 CPU 的地方继续，\n最终经 trap() 返回用户态")
    # 右列连线
    f.line([(rc, 15.2 - BH / 2), (rc, 14.0 + BH / 2)])
    f.line([(rc, 14.0 - BH / 2), (rc, 12.75 + DH / 2)])
    f.line([(rc, 12.75 - DH / 2), (rc, 11.5 + BH / 2)])
    f.text(rc + 0.2, 12.05, "是", S, ha="left")
    f.line([(rc + DW / 2, 12.75), (11.45, 12.75), (11.45, 10.35), (RX + RW, 10.35)])
    f.text(rc + DW / 2 + 0.3, 12.95, "否", S)
    f.line([(rc, 11.5 - BH / 2), (rc, 10.35 + BH / 2)])
    f.line([(rc, 10.35 - BH / 2), (rc, 9.1 + DH / 2)])
    f.line([(rc, 9.1 - DH / 2), (rc, 7.85 + BH / 2)])
    f.text(rc + 0.2, 8.4, "是", S, ha="left")
    f.line([(rc + DW / 2, 9.1), (11.15, 9.1)])
    f.text(rc + DW / 2 + 0.2, 9.3, "否", S, ha="left")
    f.line([(11.95, 9.1 - BH / 2), (11.95, 6.75), (RX + RW, 6.75)])
    f.line([(rc, 7.85 - BH / 2), (rc, 6.75 + 0.55 / 2)])
    f.line([(rc, 6.75 - 0.55 / 2), (rc, 5.6 + DH / 2)])
    f.line([(rc, 5.6 - DH / 2), (rc, 4.3 + BH / 2)])
    f.text(rc + 0.2, 4.9, "是", S, ha="left")
    f.line([(rc + DW / 2, 5.6), (11.45, 5.6), (11.45, 3.0), (RX + RW, 3.0)])
    f.text(rc + DW / 2 + 0.3, 5.8, "否", S)
    f.line([(rc, 4.3 - BH / 2), (rc, 3.0 + BH / 2)])
    # 左列“是”→ schedule()
    f.line([(lc + (DW + 0.5) / 2, 9.0), (5.9, 9.0), (5.9, 14.0), (RX, 14.0)])
    f.text(lc + (DW + 0.5) / 2 + 0.1, 9.2, "是", S, ha="left")
    # 图例
    f.text(0.5, 3.4, "说明：调度类 sched_class 提供 enqueue / dequeue / pick_next / proc_tick 四个接口，\n"
                     "框架只在上述位置调用它们；need_resched 只是“需要重新调度”的标志，\n"
                     "置位后要等到 trap() 返回用户态前或 cpu_idle 循环中才真正调用 schedule()。", S, ha="left")
    f.save("T4-sched-flow.png")


# ---------------- T7：lab6 的实现顺序（自上而下，每一层依赖上一层） ----------------
def lab_logic():
    f = Fig(11.0, 7.6)
    S = 10
    rows = [  # (左侧阶段名, 中间内容, 右侧验证方式)
        ("前序实验", "填回 lab2～lab5 代码：物理/虚拟内存、中断、进程、系统调用、COW",
         "make qemu 能运行用户程序"),
        ("调度框架", "sched_class 五个接口 + run_queue；sched_init / wakeup_proc / schedule\n通过调度类操作运行队列（功能模块一任务三）",
         "理解题，画调度流程图"),
        ("接入框架", "alloc_proc 初始化调度字段；时钟中断调用\nsched_class_proc_tick（功能模块一任务一、二）",
         "编译通过"),
        ("Round Robin", "链表队列，时间片轮转；default_sched_class（功能模块二）",
         "RR 单元测例；priority 各进程 acc 相等"),
        ("Stride", "斜堆 + stride/步长，按优先级比例分配；sched_init 切换（功能模块三）",
         "Stride 单元测例；acc 随优先级递增"),
        ("Challenge", "FIFO / SJF / SRTF / PRIO / MLFQ（Challenge 1），CFS（Challenge 2）\nmake SCHED=xxx 选择",
         "schedbench 定量对比"),
    ]
    y, H, G = 6.75, 0.82, 0.28
    for i, (a, b, c) in enumerate(rows):
        f.box(0.3, y - H, 1.7, H, a, S)
        f.box(2.3, y - H, 5.6, H, b, 9.5)
        f.box(8.2, y - H, 2.5, H, c, 9)
        f.line([(2.0, y - H / 2), (2.3, y - H / 2)], arrow=False)
        f.line([(7.9, y - H / 2), (8.2, y - H / 2)], arrow=False)
        if i < len(rows) - 1:
            f.line([(1.15, y - H), (1.15, y - H - G)])
        y -= H + G
    f.text(5.1, 7.25, "实现内容", 10.5)
    f.text(9.45, 7.25, "验证方式", 10.5)
    f.text(1.15, 7.25, "阶段", 10.5)
    f.save("T7-lab-logic.png")


FIGS = {"rr_queue": rr_queue, "sched_compare": sched_compare, "sched_flow": sched_flow, "lab_logic": lab_logic}

if __name__ == "__main__":
    for name in (sys.argv[1:] or FIGS):
        FIGS[name]()
