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


FIGS = {"rr_queue": rr_queue, "sched_compare": sched_compare}

if __name__ == "__main__":
    for name in (sys.argv[1:] or FIGS):
        FIGS[name]()
