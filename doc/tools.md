# 调度可视化与对比工具（M2.5）

这些工具只用观测接口（`schedtrace`、`getschedstat`、`getschedparams`），对任何策略都适用，不需要修改内核或策略。

| 工具 | 运行位置 | 作用 |
|---|---|---|
| `schedviz` | xv6 内 | 跑一个负载并记录 trace，结束后打印每 CPU 时间线、进程表和 CPU 表 |
| 测试失败时的时间线 | xv6 内（自动） | 用过 `trace_stop()` 的测试，`CHECK` 失败时自动打印该测试的调度过程 |
| `tools/sched-compare` | 宿主机 | 依次启动各策略，跑同样的负载，输出对比表 |
| `tools/sched-viz.py` | 宿主机 | 把 `schedviz -d` 的输出画成 HTML 甘特图 |
| `tools/xv6run.py` | 宿主机 | 启动 xv6、执行命令、取回输出（上面两个工具共用） |

分析代码在 `user/schedreport.[ch]`：`sr_analyze()` 按 pid 回放 trace（NEW/WAKE → 可运行，RUN → 运行，PREEMPT/YIELD/SLEEP/EXIT → 停止），用事件的细粒度 `time` 字段（RISC-V `time` CSR）计算运行时间、等待时间、响应时间、迁移次数和每 CPU 运行时间。时间统一以 tick 为单位，保留一位小数。

## schedviz

```
schedviz [-s] [-d] [-t ticks] [workload [n]]
  workload  cpu（默认）| io | mixed | forkburst | prio
  n         工作进程数（默认：cpu/io 为 CPU 数 + 2，mixed 4，forkburst 12，prio 3）
  -t ticks  每个进程的工作量（cpu 为计算 tick 数，io 为睡眠次数；默认 10，forkburst 为 1）
  -s        只输出一行机器可读的汇总
  -d        输出原始事件（给 tools/sched-viz.py）
```

| 负载 | 每个工作进程做什么 |
|---|---|
| `cpu` | `spin_ticks(t)` |
| `io` | `io_loop(t)`：少量计算 + `pause(1)`，循环 t 次 |
| `mixed` | 偶数号做 `cpu`，奇数号做 `io` |
| `forkburst` | 一次 fork 很多短进程，各 `spin_ticks(t)` |
| `prio` | 进程 i 先 `setpriority(自己, prio_min + i*step)` 再 `spin_ticks(t)`；不支持优先级的策略忽略该请求 |

**运行期间不打印任何东西**（控制台输出会改变调度），结束后才输出。例如 `SCHED=orig CPUS=3`：

```
$ schedviz
schedviz: policy orig, 3 cpu(s), workload cpu, 5 processes, 10 ticks each
timeline: 1 column = 1.0 tick(s); letter = process, '.' = idle
tick 1         11
cpu0 |ABCDEABCDEABCDEDEE
cpu1 |CDEABCDEABCDEABCC.
cpu2 |BCDEABCDEABCDEABB.
legend: A=4(cpu) B=5(cpu) C=6(cpu) D=7(cpu) E=8(cpu) F=3(main)

processes (times in ticks; resp = first run - creation):
sym pid  role       run   wait  resp  runs preempt sleep migr   cpu0   cpu1   cpu2
A   4    cpu        9.4    6.1   0.1    11      10     0   10    3.0    3.4    3.0
...
cpus (window 17 ticks):
cpu    util   busy  picks preempt steals  rq_spins
0       97%   17.0     18      17      0         0
...
```

可以看到原版 xv6 调度每个 tick 都换进程，而且进程几乎每次都换 CPU（`migr` 列，这是 M5 亲和性要解决的问题）。

- **时间线**：每列 1 tick（trace 太长时自动加倍），每格显示这一列里运行时间最长的进程；运行不到一列 10% 的格子显示 `.`。每 60 列换行。
- **进程表**：`run` 运行时间，`wait` 可运行但未运行的时间，`resp` 从创建到第一次运行，`runs` 被选中次数，`preempt` 被抢占次数，`sleep` 睡眠次数，`migr` 相邻两次运行在不同 CPU 上的次数，`cpuN` 在各 CPU 上的运行时间。
- **CPU 表**：`util` 繁忙比例，`picks` 选中进程次数，`preempt` 抢占次数，`steals` 窃取次数（M5），`rq_spins` 就绪队列锁的自旋次数（来自 `getschedstat` 前后差值，衡量锁竞争）。

`-s` 的输出（汇总只统计工作进程，不含 schedviz 自己）：

```
SUMMARY policy=rr ncpu=1 workload=cpu nproc=3 span=29.7 util=99 jain=999 resp=1.8 wait=19.8 switches=19 migr=0 steals=0 rq_spins=0 dropped=0
```

`jain` 是各进程运行时间的 Jain 公平指数 ×1000。

## 测试失败时自动打印调度过程

`trace_stop()` 成功后会登记这段 trace；之后如果 `CHECK` 失败，在 FAIL 行后面打印时间线和进程表。评分脚本把有失败的 suite 的完整输出存到 `grade-<suite>.out`，所以失败的调度过程也在里面。例如用"唤醒时不重置时间片"的 RR 变体运行 `rrtest rr_sleep_reset`：

```
test rr_sleep_reset: FAIL: after waking up, pid 9 ran 1 ticks before preemption (timeslice 2) [user/rrtest.c:206]
--- schedule of the failed test ---
timeline: 1 column = 1.0 tick(s); letter = process, '.' = idle
tick 1         11        21        31        41        51
cpu0 |ABBCCDDAABBCCDDEEAABBCCDDEAABBCCDDDEAABBCCDDEEAABBCCDDAABBCC
...
--- end of schedule ---
```

时间线里 `E`（睡眠进程）有时只运行 1 格就被换下，正是 bug 所在。测试不需要为此写任何代码；自定义的失败输出可以设置 `sl_on_fail`。

## tools/sched-compare

```bash
tools/sched-compare                          # 所有已实现的策略 × CPUS=1,3 × 4 种负载
tools/sched-compare -p rr,orig -c 3 -w cpu,mixed -n 3   # 每项跑 3 次取平均
tools/sched-compare -m TIMESLICE=4           # 额外的 make 变量
```

每个（策略, CPU 数）启动一次 xv6，对每种负载运行 `schedviz -s`。M2.5 时（orig 与 rr）的结果：

```
workload cpu
policy   cpus    span   util%    jain    resp    wait  switch    migr   steal   spins
-------------------------------------------------------------------------------------
orig        1    29.7      99     999     0.7    19.8      34       0       0       0
rr          1    29.7      99     999     1.8    19.8      19       0       0       0
orig        3    17.4      94     999     0.9     6.3      59      47       0       0
rr          3    17.6      94     999     1.0     6.6      33      20       0     238
```

- RR 的时间片是 2 tick，上下文切换（`switch`）约为 orig 的一半；代价是新进程的响应时间（`resp`）变长。
- 多核下 RR 的全局队列锁出现了竞争（`spins`），orig 没有队列所以为 0。这是 M5 每 CPU 队列要解决的问题。
- 单次运行有噪声，写报告时用 `-n 5` 以上。

## tools/sched-viz.py

```bash
tools/sched-viz.py -r "SCHED=rr CPUS=3" -c "schedviz -d mixed 6" -o rr-mixed.html
tools/sched-viz.py dump.txt -o out.html      # dump.txt 是 schedviz -d 的输出
```

生成一个独立的 HTML 文件：上半部分每个 CPU 一条泳道（哪个进程在运行），下半部分每个进程一条泳道（实心 = 运行，虚线框 = 可运行但在等 CPU，淡色 = 睡眠）。竖线是 tick 边界，鼠标悬停可以看到每段的时长和结束原因（PREEMPT/YIELD/SLEEP/EXIT）。

`schedviz -d` 的格式：

```
POLICY <name> <ncpu> <tick_interval>
ROLE <pid> <role>
EV <time> <tick> <cpu> <pid> <type> <arg>      # type 见 kernel/schedinfo.h 的 EV_*
END <dropped>
```
