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

### L1 正确性不变量（与策略无关，所有策略都必须满足）

由 `user/schedtest.c` 实现，基于 trace 和计数检查。

| 测试 | 做法 | 判据 |
|---|---|---|
| `no_double_run` | `CPUS=3`，开 trace，fork 多个 CPU 密集和 I/O 密集进程混合运行 | 任意时刻同一 pid 不会在两个 CPU 上处于 RUN 区间 |
| `no_lost_proc` | 反复 fork/exit/sleep/wakeup 压力测试 | fork N 个，`wait` 恰好回收 N 个；无超时 |
| `progress` | N 个 CPU 密集进程 | 每个进程的 `runticks > 0`（aging 关闭的非抢占优先级策略除外，由 L2 单独测） |
| `kill_runnable` / `kill_sleeping` | kill 处于不同状态的进程 | 都能被回收 |
| `accounting` | 一个进程 `spin_ticks(n)` | 其 `runticks` ≈ n（误差 ≤ 1） |

### L2 策略性质（按策略区分，`CPUS=1`）

**RR**（`user/rrtest.c`）

| 测试 | 判据 |
|---|---|
| `rr_fair` | N 个相同 CPU 密集进程跑固定时长，各自 `runticks` 的 Jain 公平指数 > 0.95，最大最小差 ≤ 2 个时间片 |
| `rr_slice` | trace 中每段连续运行长度 == `timeslice`（最后一段和被 sleep 打断的除外） |
| `rr_order` | trace 中 A 连续两次 RUN 之间，其他每个可运行进程各出现一次 |
| `rr_sleep_reset` | 进程 sleep 唤醒后的第一段运行长度 == 完整时间片 |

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

## 4. 测试库 `user/schedlib.h`

```c
void   spin_ticks(int n);                 // 占用 CPU，直到自身 runticks 增加 n
void   io_loop(int iters);                // 循环 sleep(1) + 少量计算
int    spawn(int n, void (*fn)(int idx), int *pids);
void   reap(int n);
int    pinfo_of(int pid, struct pinfo *out);
int    trace_collect(struct sched_event *buf, int n);
int    trace_no_double_run(struct sched_event *ev, int n);
double jain_index(uint64 *x, int n);      // 用整数运算实现，返回 ×1000 的值
#define CHECK(cond, fmt, ...)             // 失败时打印 "FAIL: ..." 并 exit(1)
```

每个测试程序的输出格式统一为：

```
test rr_fair: OK
test rr_slice: FAIL: slice length 3 != timeslice 2 (pid 5)
```

## 5. 评分脚本 `grade-lab-sched`

- Python 编写，仿照 MIT `gradelib`：构建内核（带指定的 `SCHED`、`CPUS`）、启动 QEMU、等待 shell 提示符、执行命令、正则匹配结果、超时判失败。
- 测试矩阵：每个策略只跑与之相关的 L2 测试；L0/L1 对所有策略都跑。
- 每项测试有分值，最后汇总：

```
== Test rr: rr_fair ==  OK (12.3s)
== Test rr: rr_slice == OK (8.1s)
...
Score: 85/100
```

- 上游自带的 `test-xv6.py` 可作为驱动 QEMU 的参考实现（它已实现启动、输入命令、匹配输出）。MIT 的 `gradelib.py` 需要另行获取，或由我们自行实现一个精简版。

## 6. 测试编写分工约束

- 测试只调用观测接口和普通系统调用。
- 测试作者不看策略代码先写判据，再与实现对齐；判据有争议时以本文档为准，修改本文档需评审。
