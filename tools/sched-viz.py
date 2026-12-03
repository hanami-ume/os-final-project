#!/usr/bin/env python3
"""Draw a schedviz trace as an HTML Gantt chart.

    tools/sched-viz.py -r "SCHED=rr CPUS=3" -c "schedviz -d mixed" -o out.html
    tools/sched-viz.py dump.txt -o out.html    # output of `schedviz -d`

The chart has one lane per cpu (which process ran when) and one lane per
process (running / runnable / sleeping), using the fine-grained `time` of
each event. Hover a bar for details.
"""

import argparse
import html
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

EV = {1: "NEW", 2: "RUN", 3: "PREEMPT", 4: "YIELD", 5: "SLEEP", 6: "WAKE",
      7: "EXIT", 8: "STEAL", 9: "DEMOTE", 10: "BOOST", 11: "PRIO",
      12: "POLICY"}
STOP = {3, 4, 5, 7}
PALETTE = ["#4e79a7", "#f28e2b", "#59a14f", "#e15759", "#76b7b2",
           "#edc948", "#b07aa1", "#ff9da7", "#9c755f", "#bab0ac"]


def parse(text):
    policy, ncpu, tick = "?", 1, 1000000
    roles, events = {}, []
    for line in text.splitlines():
        f = line.split()
        if not f:
            continue
        if f[0] == "POLICY":
            policy, ncpu, tick = f[1], int(f[2]), int(f[3])
        elif f[0] == "ROLE":
            roles[int(f[1])] = f[2]
        elif f[0] == "EV":
            t, tk, cpu, pid, typ, arg = map(int, f[1:7])
            events.append(dict(time=t, tick=tk, cpu=cpu, pid=pid, type=typ,
                               arg=arg))
    if not events:
        raise SystemExit("no events found (expected the output of "
                         "`schedviz -d`)")
    return policy, ncpu, tick, roles, events


def intervals(events):
    """Returns (cpu_bars, proc_bars, t0, t1).
    cpu_bars: (cpu, pid, start, end, how_it_ended)
    proc_bars: (pid, state, start, end) with state run/wait/sleep."""
    t0, t1 = events[0]["time"], events[-1]["time"]
    state = {}  # pid -> (state, since, cpu)
    cpu_bars, proc_bars = [], []
    for e in events:
        pid, t, typ = e["pid"], e["time"], e["type"]
        if pid <= 0:
            continue
        st, since, cpu = state.get(pid, (None, t0, -1))
        if typ in (1, 6):  # NEW, WAKE
            if st == "sleep":
                proc_bars.append((pid, "sleep", since, t))
            state[pid] = ("wait", t, -1)
        elif typ == 2:  # RUN
            if st == "wait":
                proc_bars.append((pid, "wait", since, t))
            state[pid] = ("run", t, e["cpu"])
        elif typ in STOP:
            if st in ("run", None):
                start = since if st == "run" else t0
                c = cpu if st == "run" else e["cpu"]
                cpu_bars.append((c, pid, start, t, EV[typ]))
                proc_bars.append((pid, "run", start, t))
            nxt = {3: "wait", 4: "wait", 5: "sleep", 7: None}[typ]
            state[pid] = (nxt, t, -1)
    for pid, (st, since, cpu) in state.items():
        if st == "run":
            cpu_bars.append((cpu, pid, since, t1, "end of trace"))
        if st:
            proc_bars.append((pid, st, since, t1))
    return cpu_bars, proc_bars, t0, t1


def render(policy, ncpu, tick, roles, events, title):
    cpu_bars, proc_bars, t0, t1 = intervals(events)
    pids = []
    for e in events:
        if e["pid"] > 0 and e["pid"] not in pids:
            pids.append(e["pid"])
    color = {pid: PALETTE[i % len(PALETTE)] for i, pid in enumerate(pids)}

    span = max(t1 - t0, 1)
    width, left, lane, gap = 1100, 110, 22, 6
    scale = (width - left - 10) / span
    nlanes = ncpu + 1 + len(pids)
    height = 40 + nlanes * (lane + gap) + 30

    def x(t):
        return left + (t - t0) * scale

    def ticks(d):
        return "%.2f" % (d / tick)

    def label(pid):
        r = roles.get(pid)
        return "pid %d%s" % (pid, " (%s)" % r if r else "")

    svg = []
    # Tick grid.
    first = (t0 // tick + 1) * tick
    step = tick
    while span / step > 40:
        step *= 2
    t = first
    while t < t1:
        svg.append('<line class="grid" x1="%.1f" x2="%.1f" y1="30" y2="%d"/>'
                   % (x(t), x(t), height - 25))
        svg.append('<text class="axis" x="%.1f" y="22">%d</text>'
                   % (x(t), events[0]["tick"] + (t - t0) // tick))
        t += step
    y = 36
    for c in range(ncpu):
        svg.append('<text class="lane" x="8" y="%d">cpu%d</text>'
                   % (y + lane - 7, c))
        for cpu, pid, s, e, how in cpu_bars:
            if cpu != c:
                continue
            svg.append('<rect x="%.1f" y="%d" width="%.1f" height="%d" '
                       'fill="%s"><title>%s on cpu%d: %s ticks, ended by %s'
                       '</title></rect>'
                       % (x(s), y, max((e - s) * scale, 0.5), lane,
                          color[pid], html.escape(label(pid)), c, ticks(e - s),
                          how))
        y += lane + gap
    y += lane // 2
    for pid in pids:
        svg.append('<text class="lane" x="8" y="%d">%s</text>'
                   % (y + lane - 7, html.escape(label(pid))))
        for p, st, s, e in proc_bars:
            if p != pid:
                continue
            cls = {"run": "run", "wait": "wait", "sleep": "sleep"}[st]
            fill = color[pid] if st == "run" else "none"
            svg.append('<rect class="%s" x="%.1f" y="%d" width="%.1f" '
                       'height="%d" fill="%s" stroke="%s"><title>%s %s: '
                       '%s ticks</title></rect>'
                       % (cls, x(s), y + (0 if st == "run" else 5),
                          max((e - s) * scale, 0.5),
                          lane if st == "run" else lane - 10, fill,
                          color[pid], html.escape(label(pid)),
                          {"run": "running", "wait": "runnable",
                           "sleep": "sleeping"}[st], ticks(e - s)))
        y += lane + gap

    return TEMPLATE % dict(
        title=html.escape(title), policy=html.escape(policy), ncpu=ncpu,
        span=ticks(span), nev=len(events), width=width, height=height,
        svg="\n".join(svg))


TEMPLATE = """<!doctype html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%(title)s</title>
<style>
:root { --bg: #ffffff; --fg: #222; --muted: #888; --grid: #e6e6e6; }
@media (prefers-color-scheme: dark) {
  :root { --bg: #181a1b; --fg: #ddd; --muted: #999; --grid: #333; }
}
body { background: var(--bg); color: var(--fg);
       font: 14px system-ui, sans-serif; margin: 16px; }
.wrap { overflow-x: auto; }
svg text { fill: var(--fg); font-size: 12px; }
svg text.axis { fill: var(--muted); font-size: 10px; text-anchor: middle; }
line.grid { stroke: var(--grid); }
rect.wait { stroke-dasharray: 3 2; opacity: .9; }
rect.sleep { opacity: .35; }
.key span { display: inline-block; margin-right: 16px; }
</style></head><body>
<h2>%(title)s</h2>
<p>policy <b>%(policy)s</b>, %(ncpu)s cpu(s), %(span)s ticks,
%(nev)s events. Top: what each cpu ran. Bottom: each process &mdash;
solid = running, dashed = runnable (waiting for a cpu), faint = sleeping.
Grid lines are ticks; hover a bar for details.</p>
<div class="wrap"><svg width="%(width)d" height="%(height)d">
%(svg)s
</svg></div>
</body></html>
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("dump", nargs="?", help="file with `schedviz -d` output")
    ap.add_argument("-r", "--run", help='make variables, e.g. "SCHED=rr CPUS=3"')
    ap.add_argument("-c", "--cmd", default="schedviz -d mixed",
                    help="xv6 command to run with --run")
    ap.add_argument("-o", "--out", default="sched-viz.html")
    args = ap.parse_args()

    if args.run:
        from xv6run import Xv6
        with Xv6(args.run.split()) as vm:
            text = vm.run(args.cmd)
        title = "%s: %s" % (args.run, args.cmd)
    elif args.dump:
        with open(args.dump) as f:
            text = f.read()
        title = os.path.basename(args.dump)
    else:
        ap.error("give a dump file or --run")

    policy, ncpu, tick, roles, events = parse(text)
    with open(args.out, "w") as f:
        f.write(render(policy, ncpu, tick, roles, events, title))
    print("wrote %s (%d events)" % (args.out, len(events)))


if __name__ == "__main__":
    main()
