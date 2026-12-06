#!/usr/bin/env python3
"""Draw the figures of doc/report-task2.md (PNG, 200 dpi) into doc/figures/.

    pip install matplotlib
    python3 doc/figures/make_figures.py

Data: doc/compare.md (tools/sched-compare, 5 runs averaged).
Needs a CJK font (WenQuanYi Zen Hei / Noto Sans CJK); see FONTS.
"""

import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib import font_manager
from matplotlib.patches import FancyArrowPatch, FancyBboxPatch, Rectangle

OUT = os.path.dirname(os.path.abspath(__file__))
FONTS = ["WenQuanYi Zen Hei", "Noto Sans CJK SC", "Source Han Sans SC",
         "Microsoft YaHei", "PingFang SC", "SimHei"]
have = {f.name for f in font_manager.fontManager.ttflist}
plt.rcParams["font.sans-serif"] = [f for f in FONTS if f in have] + ["DejaVu Sans"]
plt.rcParams["axes.unicode_minus"] = False

# Reference categorical palette, light mode (dataviz skill), plus inks.
BLUE, ORANGE, AQUA, YELLOW, MAGENTA, GREEN, VIOLET, RED = (
    "#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17",
    "#6a4ce2", "#ec4647")
INK, INK2, GRID, MUTED = "#191919", "#666666", "#e5e5e5", "#b8b8b8"
FILL = "#f3f6fb"


def save(fig, name):
    fig.savefig(os.path.join(OUT, name), dpi=200, bbox_inches="tight",
                facecolor="white")
    plt.close(fig)
    print("wrote", name)


def style(ax):
    for s in ("top", "right", "left"):
        ax.spines[s].set_visible(False)
    ax.spines["bottom"].set_color(MUTED)
    ax.tick_params(colors=INK2, length=0)
    ax.yaxis.grid(True, color=GRID, linewidth=0.8)
    ax.set_axisbelow(True)


def box(ax, x, y, w, h, text, fc=FILL, ec=INK2, fs=10, color=INK, lw=1.0,
        style="round,pad=0.02,rounding_size=0.08", **kw):
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle=style, fc=fc, ec=ec,
                                lw=lw))
    ax.text(x + w / 2, y + h / 2, text, ha="center", va="center", fontsize=fs,
            color=color, **kw)


def arrow(ax, p, q, color=INK2, lw=1.2, ls="-", rad=0.0, text=None,
          tpos=None, fs=9, tcolor=None):
    ax.add_patch(FancyArrowPatch(p, q, arrowstyle="-|>", mutation_scale=12,
                                 color=color, lw=lw, linestyle=ls,
                                 connectionstyle="arc3,rad=%s" % rad))
    if text:
        x, y = tpos or ((p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
        ax.text(x, y, text, fontsize=fs, color=tcolor or color, ha="center",
                va="center",
                bbox=dict(fc="white", ec="none", pad=1.5))


def canvas(w, h, xlim, ylim):
    fig, ax = plt.subplots(figsize=(w, h))
    ax.set_xlim(*xlim)
    ax.set_ylim(*ylim)
    ax.axis("off")
    return fig, ax


# Figure 1: MLFQ.
def fig_mlfq():
    fig, ax = canvas(9, 4.6, (0, 10), (0, 5.4))
    slices = [1, 2, 4, 8]
    for k in range(4):
        y = 4.2 - k * 1.05
        ax.text(0.15, y + 0.35, "level %d" % k, fontsize=10, color=INK,
                va="center")
        ax.text(0.15, y + 0.02, "配额 %d tick" % slices[k], fontsize=8.5,
                color=INK2, va="center")
        ax.add_patch(Rectangle((1.6, y), 4.6, 0.7, fc=FILL, ec=MUTED, lw=1))
        # queue slots
        for i in range(5):
            ax.add_patch(Rectangle((1.75 + i * 0.88, y + 0.12), 0.72, 0.46,
                                   fc="white", ec=GRID, lw=0.8))
    # an I/O process at level 0, a CPU-bound one at level 3
    box(ax, 1.75, 4.32, 0.72, 0.46, "I/O", fc=AQUA, ec=AQUA, fs=9,
        color="white", style="square,pad=0")
    box(ax, 1.75, 1.17, 0.72, 0.46, "CPU", fc=ORANGE, ec=ORANGE, fs=9,
        color="white", style="square,pad=0")
    ax.text(3.95, 5.15, "高优先级 → 先运行；同层轮转", fontsize=9.5,
            color=INK2, ha="center")
    # new process
    box(ax, 7.3, 4.25, 1.6, 0.6, "新进程", fc="white", ec=INK2)
    arrow(ax, (7.3, 4.55), (6.25, 4.55), color=INK, text="规则 3",
          tpos=(6.78, 4.85), fs=8.5)
    # demote arrows
    for k in range(3):
        y = 4.2 - k * 1.05
        arrow(ax, (6.45, y + 0.2), (6.45, y - 0.65), color=ORANGE, lw=1.4)
    ax.text(6.65, 2.6, "用完本层配额\n→ 降一层（规则 4）", fontsize=9,
            color=INK, va="center")
    # boost
    arrow(ax, (8.4, 1.0), (8.4, 4.1), color=BLUE, lw=1.6, rad=0.0)
    ax.text(8.6, 2.0, "每 50 tick\nboost：全部\n回 level 0\n（规则 5）",
            fontsize=9, color=INK, va="center")
    ax.text(3.95, 0.35,
            "I/O 进程很少用满配额，留在高层；计算进程逐层下沉，在底层用长时间片运行",
            fontsize=9, color=INK2, ha="center")
    save(fig, "fig1-mlfq.png")


# Figure 2: global queue vs per-cpu queues.
def fig_queues():
    fig, ax = canvas(10, 4.6, (0, 20), (0, 9.2))

    def mlfq(x, y, w, n=3, fill=None):
        for k in range(n):
            ax.add_patch(Rectangle((x, y + (n - 1 - k) * 0.55), w, 0.42,
                                   fc=FILL, ec=MUTED, lw=0.9))
        if fill:
            for (k, i, c) in fill:
                ax.add_patch(Rectangle((x + 0.15 + i * 0.6,
                                        y + (n - 1 - k) * 0.55 + 0.06),
                                       0.48, 0.30, fc=c, ec="none"))

    # left: global
    ax.text(4.6, 8.7, "全局队列（mlfq）", fontsize=12, color=INK,
            ha="center", weight="bold")
    mlfq(2.3, 4.6, 4.6, fill=[(0, 0, BLUE), (0, 1, BLUE), (1, 0, BLUE),
                              (2, 0, BLUE), (2, 1, BLUE), (2, 2, BLUE)])
    box(ax, 2.3, 6.35, 4.6, 0.55, "一把锁", fc="white", ec=RED, color=RED,
        fs=9.5)
    for i, x in enumerate((1.0, 4.0, 7.0)):
        box(ax, x, 1.4, 2.2, 0.9, "CPU%d" % i, fc="white", ec=INK2)
        arrow(ax, (x + 1.1, 2.35), (4.6, 4.5), color=INK2, lw=1.0)
    ax.text(4.6, 0.55, "所有 CPU 的入队、出队抢同一把锁；\n进程每次被任意 CPU 取走，频繁迁移",
            fontsize=9, color=INK2, ha="center")
    ax.plot([10, 10], [0.3, 8.9], color=GRID, lw=1)

    # right: per-cpu
    ax.text(15.2, 8.7, "每 CPU 队列（percpu，方案 A）", fontsize=12,
            color=INK, ha="center", weight="bold")
    xs = (10.8, 13.9, 17.0)
    fills = [[(0, 0, BLUE), (1, 0, BLUE), (2, 0, BLUE), (2, 1, BLUE)],
             [(1, 0, BLUE), (2, 0, BLUE)], []]
    for i, x in enumerate(xs):
        mlfq(x, 4.6, 2.5, fill=fills[i])
        box(ax, x, 6.35, 2.5, 0.55, "锁 %d" % i, fc="white", ec=INK2, fs=9)
        box(ax, x + 0.15, 1.4, 2.2, 0.9, "CPU%d" % i, fc="white", ec=INK2)
        arrow(ax, (x + 1.25, 4.5), (x + 1.25, 2.35), color=INK2, lw=1.0)
    ax.text(18.45, 4.15, "队列为空", fontsize=8.5, color=INK2, ha="left")
    # steal: from cpu0 level-0 tail to cpu2
    arrow(ax, (12.2, 5.85), (17.0, 5.6), color=ORANGE, lw=1.6, ls="--",
          rad=-0.25, text="偷取：最高非空层的队尾", tpos=(14.6, 7.6),
          fs=9, tcolor=INK)
    ax.text(15.2, 0.55, "每个 CPU 只锁自己的队列；唤醒回到上次运行的 CPU；\n"
            "本地为空时只拿受害者一把锁偷取",
            fontsize=9, color=INK2, ha="center")
    save(fig, "fig2-queues.png")


# Figure 3: framework structure.
def fig_framework():
    fig, ax = canvas(10, 5.6, (0, 20), (0, 11.2))
    names = ["orig", "rr", "prio", "mlfq", "percpu"]
    for i, n in enumerate(names):
        x = 0.6 + i * 2.72
        hl = n == "percpu"
        box(ax, x, 9.4, 2.55, 1.0, "sched_%s.c" % n, fc=BLUE if hl else "white",
            ec=BLUE if hl else INK2, color="white" if hl else INK, fs=8.5)
        arrow(ax, (x + 1.27, 9.35), (x + 1.27, 8.35), color=MUTED, lw=1.0)
    ax.text(7.4, 10.8, "策略：只决定队列怎么组织、下一个运行谁（make SCHED=<name> 选择）",
            fontsize=9.5, color=INK2, ha="center")
    box(ax, 0.6, 6.9, 13.4, 1.4,
        "struct sched_policy 回调表\n"
        "enqueue · pick_next · steal · idle · tick · should_preempt · periodic · params",
        fc=FILL, ec=BLUE, fs=10, lw=1.4)
    box(ax, 0.6, 3.6, 13.4, 2.6,
        "sched_core.c（框架）\n调度循环 · 状态转换 · 时钟钩子 · 记账 · trace · 观测系统调用",
        fc="white", ec=INK2, fs=10.5)
    arrow(ax, (7.3, 6.3), (7.3, 6.85), color=INK2)
    hooks = [("fork / userinit", "→ enqueue(NEW)"),
             ("wakeup / kill", "→ enqueue(WAKEUP)"),
             ("时钟中断", "→ tick → yield"),
             ("scheduler()", "→ pick_next/steal/idle")]
    for i, (a, b) in enumerate(hooks):
        x = 0.6 + i * 3.4
        box(ax, x, 0.5, 3.2, 1.6, "%s\n%s" % (a, b), fc="white", ec=MUTED,
            fs=8.5)
        arrow(ax, (x + 1.6, 2.15), (x + 1.6, 3.55), color=INK2, lw=1.0)
    ax.text(0.6, 2.85, "xv6 原有代码中的钩子点", fontsize=9, color=INK2,
            ha="left", bbox=dict(fc="white", ec="none", pad=1))
    # observation interface
    box(ax, 15.2, 4.3, 4.3, 3.4,
        "观测接口\n\ngetpinfo\ngetschedstat\nschedtrace\ngetschedparams",
        fc="white", ec=AQUA, fs=9.5, lw=1.4)
    arrow(ax, (14.05, 4.9), (15.15, 5.6), color=AQUA, lw=1.3)
    box(ax, 15.2, 0.5, 4.3, 2.6, "用户态测试\nschedtest · mlfqtest\nsmptest · schedviz",
        fc=AQUA, ec=AQUA, color="white", fs=9.5)
    arrow(ax, (17.35, 4.25), (17.35, 3.15), color=AQUA, lw=1.3)
    save(fig, "fig3-framework.png")


# Figure 4: migrations and average wait, CPUS=3, cpu workload.
def fig_migrations():
    pol = ["orig", "rr", "mlfq\n（全局队列）", "percpu\n（每 CPU）"]
    migr = [42, 23, 15, 2]
    wait = [6.3, 6.9, 6.0, 4.7]
    colors = [MUTED, MUTED, MUTED, BLUE]
    fig, axes = plt.subplots(1, 2, figsize=(9, 3.6))
    for ax, vals, title, fmt in (
            (axes[0], migr, "迁移次数（相邻两次运行不在同一 CPU）", "%d"),
            (axes[1], wait, "平均等待（tick）", "%.1f")):
        bars = ax.bar(pol, vals, color=colors, width=0.55, edgecolor="white",
                      linewidth=2)
        for b, v in zip(bars, vals):
            ax.text(b.get_x() + b.get_width() / 2, v, fmt % v, ha="center",
                    va="bottom", fontsize=10, color=INK)
        ax.set_title(title, fontsize=11, color=INK, loc="left")
        style(ax)
        ax.set_ylim(0, max(vals) * 1.18)
    fig.suptitle("3 核、5 个计算进程（cpu 负载，5 次平均）", fontsize=10,
                 color=INK2, x=0.01, ha="left", y=1.02)
    fig.tight_layout()
    save(fig, "fig4-migrations.png")


# Figure 5: percpu ablation.
def fig_ablation():
    groups = [("关闭偷取", "cpu 负载：总耗时（tick）", 17.3, 20.5, "%.1f"),
              ("关闭亲和性", "io 负载：迁移次数", 13, 26, "%d"),
              ("关闭空闲轮询", "mixed 负载：总耗时（tick）", 10.5, 12.8, "%.1f")]
    fig, axes = plt.subplots(1, 3, figsize=(10, 3.6))
    for ax, (off, title, a, b, fmt) in zip(axes, groups):
        bars = ax.bar(["默认", off], [a, b], color=[BLUE, ORANGE], width=0.55,
                      edgecolor="white", linewidth=2)
        for bar, v in zip(bars, (a, b)):
            ax.text(bar.get_x() + bar.get_width() / 2, v, fmt % v,
                    ha="center", va="bottom", fontsize=10, color=INK)
        pct = (b - a) / a * 100
        ax.text(0.5, 0.93, "+%.0f%%" % pct, transform=ax.transAxes,
                ha="center", fontsize=11, color=INK, weight="bold")
        ax.set_title(title, fontsize=10.5, color=INK, loc="left")
        style(ax)
        ax.set_ylim(0, b * 1.3)
    fig.suptitle("percpu 分别关掉一个机制（3 核，5 次平均）", fontsize=10,
                 color=INK2, x=0.01, ha="left", y=1.02)
    fig.tight_layout()
    save(fig, "fig5-ablation.png")


# Figure 6: reparent2, before and after idle polling (schematic).
def fig_reparent2():
    fig, axes = plt.subplots(2, 1, figsize=(10, 4.6), sharex=True)
    T = 10.0  # ms

    def lane(ax, y, segs, label):
        ax.text(-0.25, y, label, ha="right", va="center", fontsize=10,
                color=INK)
        ax.plot([0, T], [y, y], color=GRID, lw=0.8, zorder=0)
        for (a, b, c, t) in segs:
            ax.add_patch(Rectangle((a, y - 0.3), b - a, 0.6, fc=c, ec="white",
                                   lw=1.5))
            if t:
                ax.text((a + b) / 2, y, t, ha="center", va="center",
                        fontsize=8.5, color="white" if c != FILL else INK2)

    ax = axes[0]
    lane(ax, 2, [(0, T, FILL, "")], "CPU0")
    ax.text(0.15, 2, "空闲：睡在 wfi，直到自己的下一个 tick", fontsize=8.5, color=INK2, va="center")
    lane(ax, 1, [(0, 4.4, VIOLET, "usertests 子进程"),
                 (4.4, 5.4, AQUA, "init"),
                 (5.4, 9.6, VIOLET, "usertests 子进程"),
                 (9.6, 10, AQUA, "")], "CPU1")
    lane(ax, 0, [(0, 10, VIOLET, "usertests 子进程")], "CPU2")
    for w, r in ((3.4, 4.4), (8.6, 9.6)):
        ax.annotate("", xy=(r, 1.45), xytext=(w, 1.45),
                    arrowprops=dict(arrowstyle="-|>", color=RED, lw=1.3))
        ax.text(w, 1.62, "init 被唤醒，排在 CPU1 队列", fontsize=8,
                color=INK, ha="left")
    ax.set_title("修复前：init 每次要等约 1 ms，回收孤儿跟不上 fork，64 项进程表被占满",
                 fontsize=10.5, color=INK, loc="left")

    ax = axes[1]
    lane(ax, 2, [(0, 3.4, FILL, "空闲"), (3.4, 3.5, YELLOW, ""),
                 (3.5, 4.5, AQUA, "init"), (4.5, 4.6, YELLOW, ""),
                 (4.6, 8.6, FILL, "空闲"), (8.6, 8.7, YELLOW, ""),
                 (8.7, 9.7, AQUA, "init"), (9.7, 10, FILL, "")], "CPU0")
    lane(ax, 1, [(0, 10, VIOLET, "usertests 子进程")], "CPU1")
    lane(ax, 0, [(0, 10, VIOLET, "usertests 子进程")], "CPU2")
    ax.text(3.45, 2.55, "刚空闲的 CPU 轮询 0.1 tick，看到 init 入队立即偷走",
            fontsize=8, color=INK, ha="left")
    ax.set_title("修复后（空闲轮询）：init 约 20 µs 内开始运行",
                 fontsize=10.5, color=INK, loc="left")
    for ax in axes:
        ax.set_ylim(-0.6, 2.9)
        ax.set_xlim(-0.1, T)
        ax.set_yticks([])
        for s in ("top", "right", "left"):
            ax.spines[s].set_visible(False)
        ax.spines["bottom"].set_color(MUTED)
        ax.tick_params(colors=INK2)
    axes[1].set_xlabel("时间（ms，示意）", color=INK2)
    fig.tight_layout()
    save(fig, "fig6-reparent2.png")


if __name__ == "__main__":
    fig_mlfq()
    fig_queues()
    fig_framework()
    fig_migrations()
    fig_ablation()
    fig_reparent2()
