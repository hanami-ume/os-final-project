# 测试设计

## 1. 参照 MIT 6.1810 的测试哲学

| MIT 的做法 | 例子 | 我们的对应 |
|---|---|---|
| 只测外部可观察的行为，不测内部实现 | `cowtest` 只看 fork 后内存是否够、数据是否正确 | 测试只依赖观测接口（`sched-api.md` §4），不关心队列怎么实现 |
| 用户态测试程序 + `make grade` | `gradelib.py` 启动 QEMU、向 shell 输入命令、正则匹配 `OK` | `grade-lab-sched` 同样驱动 QEMU，匹配 `test xxx: OK` |
| 需要看内部时开一个很小的观测接口 | lock lab 的 `statistics`、traps lab 的 `sigalarm` | `getpinfo` / `getschedstat` / `schedtrace` |
| 断言写成宽松界限 | kalloc 竞争次数 < 阈值 | 公平指数 > 0.9、比例 > 70% 等 |
| 回归测试一直要过 | `usertests` | 所有策略下 `usertests -q` 必须通过 |
| 每个测试独立、有超时 | `run_test(..., timeout=...)` | 同 |

## 2. 稳定性原则（最重要）

调度测试最容易写成"看 printf 是否交替出现"，这在 QEMU 上非常不稳定。规则：

1. **以内核记账的 tick 为准**（`runticks`、`waitticks`、trace 中的 tick），不用 `uptime` 算墙上时间，不看输出交错。
2. **单 CPU 语义测试固定 `CPUS=1`**。多核行为单独放在 L3。
3. **不写死参数**：时间片、级数、boost 周期等从 `getschedparams` 读出再计算预期。这样同学可以自由选择参数。
4. **阈值留余量**：考虑 ±1 tick 的边界误差，以及 shell、init 等后台进程的干扰。
5. **必要时重复**：对统计性质的测试允许运行 3 次取多数（评分脚本控制）。
6. **trace 默认关闭**，只在需要的测试中打开。

## 3. 测试分层

### L0 回归

| 测试 | 判据 |
|---|---|
| `usertests -q` | 所有策略、`CPUS=1` 和 `CPUS=3` 下均输出 `ALL TESTS PASSED` |
| `forktest` | 通过 |

### L1 正确性不变量（与策略无关，所有策略都必须满足）✅ M1 已实现

由 `user/schedtest.c` 实现，`CPUS=1` 和 `CPUS=3` 各跑一遍。

| 测试 | 做法 | 判据 |
|---|---|---|
| `params` | 读 `getschedparams`、`getschedstat`、自身 `getpinfo` | 参数合理；自己的状态是 RUNNING、`last_cpu` 合法、名字正确；非法 pid 返回 -1；`getpriority` 与 `pinfo.prio` 一致 |
| `accounting` | 单独忙等 10 tick；再 `pause(10)` | 忙等时 `runticks` 增量与经过的 tick 数相差 ≤ 2；睡眠时 `runticks` 增量 ≤ 1，`nsched` 增加 |
| `cpustat` | `pause(10)`，前后读 `getschedstat` | 空闲 tick 总数 ≥ 5×ncpu；`picks` 增加 |
| `progress` | 2×ncpu+1 个 CPU 密集子进程跑到同一个截止时间，退出码返回各自的 `runticks` | 每个子进程 `runticks > 0`；`timeslice == 0`（不按时间片轮转的策略）时跳过 |
| `no_lost_proc` | 5 轮，每轮 fork 20 个子进程（忙等 / 睡眠 / 再 fork 孙进程三种混合） | 每轮恰好回收 20 个，退出码正确，最后没有多余子进程 |
| `kill_sleeping` | 子进程阻塞在空管道上，kill 它 | kill 前状态为 SLEEPING；能被回收，退出码 -1 |
| `kill_running` | 子进程死循环，kill 它 | kill 前状态为 RUNNABLE/RUNNING；能被回收，退出码 -1 |
| `trace_events` | 开 trace，fork 一个 `pause(2)` 后退出的子进程 | trace 中按顺序出现 NEW → RUN → SLEEP → WAKE → RUN → EXIT；运行区间一致 |
| `no_double_run` | 开 trace，3×ncpu 个子进程（CPU 密集与 I/O 密集混合） | `trace_check_runs`：同一 pid 不会同时在两个 CPU 上运行，同一 CPU 不会同时运行两个 pid，结束事件的 CPU 与开始事件一致；所有子进程都运行过；trace 无丢失 |

注意：`pause()` 睡在 `&ticks` 上，每个 tick 都会被唤醒重新检查时间，所以"正在 pause 的进程"可能短暂处于 RUNNABLE。需要稳定 SLEEPING 状态的测试应阻塞在管道上。

**测试的有效性验证（M1 中做过）**：用临时写的策略检验测试本身——
- 正确的显式 FIFO 队列策略：18/18 通过（同时验证了加锁约定对队列型策略可用）；
- 丢弃 wakeup 的策略：所有测试失败（shell 的 `wait()` 永远不会被唤醒，全部超时）；
- 时钟中断不让出 CPU 的策略：`progress` 失败（"child 3 never ran"）；单核时 `kill_running` 也会挂住（死循环子进程永远不被抢占），其余测试照常通过。

### L2 策略性质（按策略区分，`CPUS=1`）

**RR**（`user/rrtest.c`）✅ M2 已实现

| 测试 | 判据 |
|---|---|
| `rr_slice` | trace 中每个以 PREEMPT 结束的运行区间长度 == `timeslice`（`CPUS=1` 时全局 tick 与本 CPU 时钟中断一一对应，所以可以要求严格相等）；其他区间 ≤ `timeslice` |
| `rr_fair` | 4 个相同 CPU 密集进程跑到同一截止时间，各自 `runticks` 的 Jain 公平指数 ≥ 0.95，极差 ≤ 2 个时间片 |
| `rr_order` | 所有子进程都运行过之后、第一个退出之前，RUN 序列以 4 为周期严格重复 |
| `rr_sleep_reset` | 一个在时间片**中途**睡下的进程（每次计算 timeslice+1 个 tick），唤醒后第一个以 PREEMPT 结束的区间长度 == `timeslice` |

RR 的 L2 suite 用默认时间片和 `TIMESLICE=4` 各跑一遍。测试有效性（变异测试）见 [`policies.md`](policies.md#rr时间片轮转m2)。

**Priority**（`user/prtest.c`）

| 测试 | 判据 |
|---|---|
| `prio_order` | 不同静态优先级的 CPU 密集进程，完成顺序与优先级一致 |
| `prio_preempt` | 低优先级进程运行中 fork/唤醒高优先级进程，高优先级进程在 ≤ 1 tick 内开始运行（抢占模式） |
| `prio_nonpreempt` | 非抢占模式下，低优先级进程不会因高优先级进程就绪而被打断 |
| `prio_starve` | aging 关闭：低优先级进程在高优先级进程持续运行期间 `runticks == 0` |
| `prio_aging` | aging 开启：低优先级进程 `runticks > 0`，且 trace 中出现 EV_PRIO 提升事件 |
| `prio_syscall` | `setpriority` / `getpriority` 读写一致；非法参数返回 -1 |

**MLFQ**（`user/mlfqtest.c`）

| 测试 | 判据 |
|---|---|
| `mlfq_new_top` | 新进程 `level == 0` |
| `mlfq_demote` | CPU 密集进程在 Σ `level_slice` 个 tick 内降到最底层 |
| `mlfq_io_stay` | I/O 密集进程（循环 sleep(1) + 少量计算）`level ≤ 1` |
| `mlfq_boost` | 经过 `boost_interval` 后，所有进程回到 `level 0`（trace 中有 EV_BOOST） |
| `mlfq_gaming` | 每次在时间片即将用完时 sleep 的进程最终仍被降级（累计计时） |
| `mlfq_response` | 交互进程的平均响应时间明显小于 RR 下的值（对比测试，可选） |

### L3 多核与性能（`CPUS=3`）

| 测试 | 判据 |
|---|---|
| `smp_balance` | 3×N 个 CPU 密集进程，各 CPU `picks` 最大/最小 < 2；空闲 tick 占比低 |
| `smp_steal` | 所有进程初始都在 CPU0 上 fork，之后其他 CPU 的 `steals > 0`，最终负载均衡 |
| `smp_affinity` | I/O 密集进程唤醒后在原 CPU 运行的比例 > 70%（`migrations / nsched` < 0.3） |
| `smp_contention` | 同一负载下 `percpu` 策略的 `rq_spins` 总和显著小于全局队列策略（对比，记录数据，不强制） |
| `smp_stress` | 长时间混合负载压力测试，无 panic、无死锁、无丢进程 |

## 4. 测试库 `user/schedlib.h` ✅

```c
int    run_test(char *name, void (*fn)(void)); // 在子进程中运行，打印 "test <name>: OK"
#define CHECK(cond, fmt, ...)                  // 失败时打印 "test <name>: FAIL: ..." 并 exit(1)

int    self_pinfo(struct pinfo *out);
uint64 self_runticks(void);
int    pinfo_of(int pid, struct pinfo *out);
void   spin_ticks(int n);    // 忙等，直到自己被记了 n 个 tick
void   spin_until(int n);    // 忙等，直到全局时钟前进 n 个 tick
void   io_loop(int iters);   // 少量计算 + pause(1)，循环 iters 次
void   burn(int units);      // 纯计算，不做系统调用
int    spawn(int n, int (*fn)(int), int *pids); // 子进程 i 以 fn(i) 的返回值退出
int    reap(int n, int *pids, int *statuses);   // 按 spawn 顺序收集退出码
struct sched_params *params(void);              // 缓存的调度参数
void   trace_start(void);
int    trace_stop(struct sched_event *buf, int max); // 有丢失时返回 -1；之后 CHECK 失败会打印这段调度
int    trace_check_runs(struct sched_event *ev, int n);
int    jain_index(uint64 *x, int n);            // ×1000
```

只需要链接测试库的程序加入 Makefile 的 `SCHEDLIB_PROGS`。

每个测试程序的输出格式统一为：

```
test rr_fair: OK
test rr_slice: FAIL: slice length 3 != timeslice 2 (pid 5)
```

`trace_stop()` 成功后，如果测试随后 `CHECK` 失败，会在 FAIL 行之后打印这段 trace 的时间线和进程表（见 [`tools.md`](tools.md)），评分脚本把它保存在 `grade-<suite>.out` 中。

另有 `user/schedinfo.c`：打印调度参数、每 CPU 统计和进程表（调试用，类似 `ps`）。内核的 Ctrl-P（`procdump`）也会打印每个进程的 prio/level/cpu/run/wait/nsched。

## 5. 评分脚本 `grade-lab-sched` ✅

Python 编写，不依赖 MIT 的 `gradelib.py`，思路相同：对每个 suite（一个内核配置：`SCHED`、`CPUS`、额外 make 变量）构建内核、启动 QEMU、等待 shell 提示符，然后**每个测试作为一条单独的命令**（如 `schedtest progress`）输入，在该测试自己的超时（默认 60 秒）前匹配 `test <name>: OK` 或 `FAIL`。某个测试超时（挂住）后会重启 xv6 再跑下一个，因此一个测试挂住不会拖垮其余测试。有失败的 suite 的完整输出保存在 `grade-<suite>.out`。

CI（`.github/workflows/test.yml`）在上游的 usertests、crash 测试之后运行 `./grade-lab-sched`。

```bash
./grade-lab-sched                  # 所有已存在的策略（kernel/sched_<name>.c）
./grade-lab-sched -p rr            # 只评某个策略（别名同 SCHED：PR、MC，不区分大小写）
./grade-lab-sched --usertests      # 同时跑上游 usertests -q（每个配置约 70 秒）
./grade-lab-sched --list           # 列出 suite 和测试
./grade-lab-sched -v               # 显示 QEMU 输出
make grade GRADEFLAGS="-p orig --usertests"
```

输出示例：

```
== orig-l1-cpu1 (SCHED=orig CPUS=1) ==
  params           OK    (0.5s)
  accounting       OK    (2.0s)
  ...
== bugnopre-l1-cpu3 (SCHED=bugnopre CPUS=3) ==
  progress         FAIL  (7.1s) FAIL: child 3 (pid 14) never ran [user/schedtest.c:117]
Score: 28/28
```

测试矩阵：每个策略都跑 L1（`CPUS=1` 和 `CPUS=3`）；L2/L3 suite 随各策略的测试程序加入（`SUITES` 表）；`--usertests` 时加上 L0。

## 6. 测试编写分工约束

- 测试只调用观测接口和普通系统调用。
- 测试作者不看策略代码先写判据，再与实现对齐；判据有争议时以本文档为准，修改本文档需评审。
