# OS Lab 10 任务 2（方案 A）：每 CPU 多级反馈队列

来源：武汉大学《操作系统设计及实践》实验十（期末任务，2026 年 12 月）课件。任务 2"优化进程调度机制"，方案 A"实现多级反馈队列的调度算法"。

本仓库的 `percpu` 策略（`kernel/sched_percpu.c`）就是方案 A 的实现。它建立在 Lab 8 的调度框架之上（[`sched-api.md`](sched-api.md)），单核规则与 `mlfq` 策略相同，多核部分是 Lab 8 选做任务 4 的完整实现。

```
make qemu SCHED=percpu CPUS=3          # 或 SCHED=MC
$ smptest                              # 多核测试
$ schedviz mixed                       # 看各 CPU 的调度时间线
./grade-lab-sched -p percpu            # 评分（含 L1、MLFQ 规则、多核测试、非默认参数）
```

## 1. 要求与实现对照

| # | 课件要求 | 实现（`kernel/sched_percpu.c`） | 验证的测试 |
|---|---|---|---|
| ① | **Per-CPU 就绪队列**：每个 CPU 维护一套包含 3–4 级队列的私有调度结构，配有独立的锁 | `struct runqueue rqs[NCPU]`：每个 CPU 有 `MLFQ_LEVELS` 级（默认 4，可设 3）FIFO 队列、非空级位图 `nonempty`、排队数 `nr`，以及自己的自旋锁 `lock`。结构体按 64 字节对齐，避免不同 CPU 的队列落在同一 cache line | `smp_contention`（各 CPU 的 `rq_spins`，与全局队列的 `mlfq` 对比）；`smp_stress`（无死锁、无丢进程） |
| ② | **队列级联与时间片**：高优先级时间片短、低优先级长；新进程进最高级 | 第 k 级配额 `MLFQ_SLICE0 << k`（默认 1/2/4/8 tick）；`proc_init` 置 level 0 | `mlfqtest`：`mlfq_new_top`、`mlfq_demote`（`CPUS=1`） |
| ③ | **降级与防饿死**：耗尽时间片降级；定期把所有进程提升回最高级 | `tick` 中配额用完 → `level++`（EV_DEMOTE）；配额跨睡眠累计，防止刷级。CPU0 每 `MLFQ_BOOST` tick 依次锁住每个 CPU 的队列，把所有排队进程移回 level 0；正在运行或睡眠的进程通过全局 `boost_gen` 在下一次 `tick`/入队时赶上 | `mlfq_demote`、`mlfq_bottom_rr`、`mlfq_gaming`、`mlfq_boost`（`CPUS=1`）；`smp_boost`（多核：每个 CPU 上的进程在 boost 后都回到 level 0） |
| ④ | **多核负载均衡**：本地队列全空时，安全地尝试从其他 CPU 偷取高优先级进程 | `steal`：先**不加锁**读各 CPU 的 `nr`/`nonempty` 选受害者（最高的非空级优先，其次排队最多），再**只拿受害者一把锁**复查，摘下其最高非空级的**队尾**进程。空闲 CPU 上唯一的排队进程也偷：没有 IPI，那个 CPU 要睡到下一个 tick。全程最多持有一把队列锁，且不在持有队列锁时拿 `p->lock`，因此不会死锁。另外 fork 时把新进程放到负载最轻的 CPU；空闲 CPU 在睡下（`wfi`）之前先轮询各队列 0.1 tick（`PCPU_POLL`），刚空出来的 CPU 能马上接走新入队的进程 | `smp_steal`（有偷取；每个进程等待期间"有 CPU 空闲"的时间 ≤ 2 tick）；`smp_steal_prio`（受害者队列高低层混杂时，每次偷取都取最高层的进程）；`smp_balance`（fork 本身就分散到各 CPU；各 CPU 利用率 ≥ 70%；总耗时接近理想值）；`smp_forkwait`（fork/exit/wait 不因新进程落在空闲 CPU 而变慢）；`smp_idle_poll`（唤醒到刚空闲的 CPU 上的进程几十微秒内就开始运行） |
| ⑤ | **缓存亲和性**：唤醒睡眠进程时，优先加入它上次运行的 CPU 队列 | `enqueue(ENQ_WAKEUP)` 放回 `p->acct.last_cpu` 的队列；被抢占、主动让出的进程留在当前 CPU | `smp_affinity`（唤醒后在原 CPU 运行的比例 ≥ 70%；迁移次数/运行次数 ≤ 0.3） |

另外两条多核下才出现的规则（课件没有写，但不这样做 MLFQ 在多核下不成立）：

- **抢占只发生在本 CPU**：新就绪的进程只和它所在队列的那个 CPU 上正在运行的进程比较层级（`should_preempt` 比较 `newp->se.cpu_hint` 与 `cur->acct.last_cpu`）。`tick` 也只看本 CPU 的队列。测试 `smp_local_preempt`：唤醒的 I/O 进程平均在 1.5 tick 内抢占本 CPU 的 CPU 密集进程，而其他 CPU 上的进程不会被无谓地抢占。
- **没有 IPI**：xv6 没有处理器间中断，空闲 CPU 一旦在 `wfi` 中睡下，就要等到自己的下一个时钟中断才会发现新任务（或去偷取）。所以空闲 CPU 先轮询一小段时间再睡（与 Linux 的 haltpoll 同一思路），而对睡下了的 CPU，"多核响应"的判据都允许 1 tick 的延迟。

## 2. 可调参数

| 参数 | 默认 | 含义 |
|---|---|---|
| `MLFQ_LEVELS` | 4 | 每个 CPU 的级数（课件要求 3–4） |
| `MLFQ_SLICE0` | 1 | level 0 的配额，第 k 级为 `MLFQ_SLICE0 << k` |
| `MLFQ_BOOST` | 50 | boost 周期（tick），0 = 不提升 |
| `PCPU_STEAL` | 1 | 0 = 关闭偷取（对照实验用） |
| `PCPU_AFFINITY` | 1 | 0 = 唤醒时放到负载最轻的 CPU（对照实验用） |
| `PCPU_POLL` | `TICK_INTERVAL / 10` | 空闲 CPU 睡下前轮询的时钟周期数，0 = 不轮询（对照实验用） |

例如 `make qemu SCHED=percpu CPUS=3 MLFQ_LEVELS=3 MLFQ_SLICE0=2 MLFQ_BOOST=40`。所有参数通过 `getschedparams` 导出，测试据此计算预期并决定哪些测试适用。

## 3. 测试与评分

`./grade-lab-sched -p percpu` 包括：

| 套件 | 内容 |
|---|---|
| `percpu-l1-cpu1`、`percpu-l1-cpu3` | L1 不变量（与策略无关） |
| `percpu-l2-cpu1` | `mlfqtest` 全部 6 个测试：单核上 `percpu` 必须与 `mlfq` 行为一致 |
| `percpu-l3-cpu3` | `smptest` 全部 10 个测试（每个 2 分） |
| `percpu-l3-cpu2` | 同上，2 个 CPU |
| `percpu-l3-cpu3-l3` | 同上，3 级队列、配额 2/4/8、boost 40 |
| `percpu-l3-cpu3-nosteal` | `PCPU_STEAL=0 PCPU_AFFINITY=0`：偷取和亲和性测试不适用，其余必须仍然通过 |

`smptest` 每个测试的判据见 [`testing.md`](testing.md) 的 L3 一节；测试本身能抓到哪些 bug 见 [`policies.md`](policies.md#percpu每-cpu-mlfqm5)。

## 4. 验收（面试）演示建议

1. `make qemu SCHED=percpu CPUS=3`，运行 `schedinfo` 看参数（levels、slices、boost、steal、wake_affine）。
2. `schedviz mixed`：时间线上能看到 CPU 密集进程沉到底层、I/O 进程留在高层；CPU 表中每个 CPU 的 `steals`、`rq_spins`。
3. `smptest`：每个测试都会打印测得的数据（偷取次数、空闲等待时间、亲和比例、唤醒延迟），可以对照讲解。
4. 对照实验：`make qemu SCHED=percpu PCPU_STEAL=0` 后 `smptest smp_steal` 会失败；`PCPU_POLL=0` 时 `usertests` 的 `reparent2` 在 3 核下会偶发失败，时间线上能看到一个 CPU 空闲而另一个 CPU 有进程排队；`tools/sched-compare` 对比 `mlfq`（全局队列）与 `percpu` 的迁移次数和锁自旋次数。

## 5. 报告素材

- 设计：第 1 节表格 + `sched_percpu.c` 文件头注释（加锁规则）。
- 为什么锁顺序是 `p->lock → 队列锁`，以及偷取为什么只拿一把锁：[`sched-api.md`](sched-api.md) §3。
- 测试有效性（变异测试）：[`policies.md`](policies.md#percpu每-cpu-mlfqm5)。
- 数据：`smptest` 和 `tools/sched-compare` 的输出（`percpu` vs `mlfq`，`PCPU_STEAL=0/1`，`PCPU_AFFINITY=0/1`）。
- 两个真实 bug 的定位过程，适合写进报告的"遇到的问题"（[`policies.md`](policies.md#percpu每-cpu-mlfqm5)"开发中发现的问题" 1、2）：
  - `usertests` 在 3 核下超时：没有 IPI 时，不偷空闲 CPU 上的进程；
  - `reparent2` 进程表耗尽：降级的 init 等不到 CPU，修复方法是空闲轮询。
- 局限：
  - 没有 IPI。唤醒落在忙碌 CPU 上时，抢占要等那个 CPU 的下一个 tick；落在已经睡下的空闲 CPU 上时，靠其他进入调度循环的 CPU 偷取，或等它自己的 tick。
  - 轮询在每次空闲后最多空转 0.1 tick（在真机上是耗电，在 QEMU 里占宿主 CPU）。
  - 其他：按 tick 记账（总在 tick 前睡下的进程不被记账）；偷取只在本地队列全空时发生，不做周期性的主动均衡。
