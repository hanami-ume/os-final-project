# 调度策略设计说明

每个策略是 `kernel/sched_<name>.c` 中的一个 `struct sched_policy`（接口见 [`sched-api.md`](sched-api.md)），用 `make qemu SCHED=<name>` 选择。本文记录各策略的设计、与课件要求的对应关系，以及测试如何验证。

| 策略 | 文件 | 里程碑 | 状态 |
|---|---|---|---|
| `orig` | `kernel/sched_orig.c` | M1 | ✅ 基线 |
| `rr` | `kernel/sched_rr.c` | M2 | ✅ |
| `prio` | `kernel/sched_prio.c` | M3 | ✅ |
| `mlfq` | `kernel/sched_mlfq.c` | M4 | ✅ |
| `percpu` | `kernel/sched_percpu.c` | M5 | 待做 |

---

## orig：原版 xv6 调度（基线）

- **没有就绪队列**：`enqueue` 什么都不做；`pick_next` 从本 CPU 上次选中的位置之后环形扫描进程表，返回第一个 RUNNABLE 的进程（扫描时短暂持有各 `p->lock`，返回后框架会再加锁复查）。
- **每个 tick 都让出 CPU**：`tick` 总是返回 1，时间片 = 1 tick。
- 这正是上游 `scheduler()` 的行为（它的 for 循环跑完一轮后从头再来，等价于环形扫描），作为其他策略的对照。
- 多核下，同一进程在不同 CPU 之间频繁迁移（`schedinfo` 中 `migr` 列很大）。这是 M5 亲和性优化的出发点。

---

## rr：时间片轮转（M2）

### 设计

- **一个全局 FIFO 就绪队列**，用 `rq_lock` 保护（自旋次数计入 `cpustat.rq_spins`）。队列通过 `p->se.rq_next` 串成单链表，`p->se.on_rq` 用于检测重复入队。
- **入队时总是给满时间片**：`enqueue` 把 `slice_left` 设为 `TIMESLICE`，无论是新进程（`ENQ_NEW`）、时间片用完（`ENQ_PREEMPT`）还是被唤醒（`ENQ_WAKEUP`），然后追加到队尾。
- **每个 tick 减 1，减到 0 才让出**：`tick` 返回 `--slice_left <= 0`。
- `pick_next` 摘下队头。

### 与课件要求的对应

| 课件要求 | 实现 |
|---|---|
| `struct proc` 增加时间片字段，新建或唤醒时给满时间片 | `p->se.slice_left`；`enqueue` 对 `ENQ_NEW`/`ENQ_WAKEUP` 都重置 |
| 每个时钟中断减 1，耗尽才 yield 并重置 | `rr_tick`；重置放在随后的 `enqueue(ENQ_PREEMPT)` 中 |
| 主动 sleep 前重置时间片，保证唤醒后有完整时间 | 在**唤醒入队**时重置，效果相同（进程睡眠期间不会用到 `slice_left`），而且不需要在框架里给 sleep 加钩子 |
| 调度器从上次运行位置的下一个开始扫描，防止前排进程霸占 CPU | 用 FIFO 队列代替扫描：被抢占的进程排到队尾，天然保证"每个可运行进程运行一次之后才轮到它" |
| 先单 CPU，再考虑多 CPU 并发 | 全局队列 + 一把锁，多核下也正确（L1 在 `CPUS=3` 下通过）；多核的锁竞争问题留给 M5 |

### 参数

- `TIMESLICE`（默认 2 tick），例如 `make qemu SCHED=rr TIMESLICE=4`。通过 `getschedparams` 导出，测试据此计算预期。

### 测试（`user/rrtest.c`，`CPUS=1`）

| 测试 | 判据 |
|---|---|
| `rr_slice` | 每个以 PREEMPT 结束的运行区间恰好 `timeslice` 个 tick |
| `rr_fair` | 4 个相同 CPU 密集进程的 `runticks`：Jain 指数 ≥ 0.95，极差 ≤ 2 个时间片 |
| `rr_order` | 所有子进程都运行过之后，RUN 序列以 4 为周期严格重复 |
| `rr_sleep_reset` | 睡眠进程在时间片中途睡下，唤醒后第一个以 PREEMPT 结束的区间仍是完整的 `timeslice` |

评分时 RR 的 L2 测试用默认时间片和 `TIMESLICE=4` 各跑一遍，确保测试和实现都没有写死参数。

**测试有效性**：用三个有 bug 的 RR 变体验证测试能抓到 bug：

| 变体 | 被哪些测试抓到 |
|---|---|
| 唤醒时不重置时间片 | `rr_sleep_reset`（"after waking up, pid 9 ran 1 ticks before preemption (timeslice 2)"） |
| 被抢占的进程插到队头（LIFO） | `rr_fair`（Jain 0.25）、`rr_order`、`rr_sleep_reset` |
| 每个 tick 都让出但声称 timeslice=2 | `rr_slice`、`rr_sleep_reset` |

其中第一个变体一开始**没有**被抓到：睡眠进程每次计算 3 个完整时间片，总是在时间片边界上睡下，剩余时间片恰好是满的。改为计算"一个时间片 + 1 tick"，让它在时间片中途睡下后才抓到。这说明测试也需要被测试。

---

## prio：优先级调度（M3）

### 设计

- **数值越小优先级越高**，范围 `[PRIO_MIN, PRIO_MAX]`（默认 0..19，默认值 10）。
- **每个优先级一个 FIFO 队列（双向链表）+ 一个 32 位位图**标记非空队列，全部由一把 `rq_lock` 保护。`pick_next` 取最高非空队列的队头。xv6 内核没有 libgcc，rv64gc 也没有 ctz 指令，所以查位图用一个最多 32 次的循环。
- **同优先级轮转**：入队时给满时间片（`TIMESLICE`）。时间片用完时，只有当有**同级或更高**优先级的进程在等，才让出 CPU；否则直接开始新的时间片（避免无意义的上下文切换）。
- **抢占**（`PREEMPT=1`，默认）：
  - 新就绪进程比某个正在运行的进程优先级高时，`should_preempt` 返回 1，框架让那个 CPU 在下一个 tick 重新调度（xv6 没有 IPI）。
  - `tick` 里也检查位图：队列中有更高优先级的进程（例如被 aging 提上来的）就让出。
- **非抢占**（`PREEMPT=0`）：不因优先级抢占，但时间片照常轮转（时间片结束时让给同级或更高优先级的进程）。严格的"运行到结束"会让一个死循环进程永远霸占 CPU（L1 的 `kill_running` 会挂住），不适合作为默认语义；这一点作为讨论写进报告。
- **aging**（`AGING_INTERVAL=n`，默认 10）：
  - `periodic` 每 n 个 tick 扫一遍队列，把已经等待至少 n 个 tick 的进程提升一级，并记录 EV_PRIO 事件。
  - 进程被选中运行时恢复为基础优先级（`base_prio`），所以 aging 只帮助它得到 CPU，不会永久改变它的优先级。
  - `AGING_INTERVAL=0` 即静态优先级。
- **新进程从 `PRIO_DEFAULT` 开始**，不继承父进程的优先级。这样测试可以在 fork 之后立即设置子进程的优先级，不会出现子进程以父进程的高优先级先跑起来的竞争。
- **`setpriority`** 同时设置当前优先级和基础优先级；如果进程在队列中，就把它移到新优先级的队尾。

加锁：`p->lock → rq`。队列中进程的优先级只在持有 `rq` 时修改：aging 只持有 `rq`，`setprio` 同时持有两把锁。

### 与课件要求的对应

| 课件要求 | 实现 |
|---|---|
| `struct proc` 增加优先级字段 | `p->se.prio`（当前）、`p->se.base_prio`（基础） |
| 静态 / 动态优先级 | `AGING_INTERVAL=0` / `>0` |
| 抢占 / 非抢占 | `PREEMPT=1` / `0`（编译选项，通过 `getschedparams().preemptive` 导出） |
| 防止饥饿（aging） | `prio_periodic`：等待满一个间隔提升一级；运行后恢复 |
| 提供设置优先级的系统调用 | `setpriority(pid, prio)` / `getpriority(pid)`（框架提供系统调用，策略实现 `setprio` 回调） |
| 选择优先级最高的进程 | 位图找最高非空队列，O(级数) |

### 参数

`PRIO_MIN`、`PRIO_MAX`（级数 ≤ 32）、`PRIO_DEFAULT`、`TIMESLICE`、`AGING_INTERVAL`、`PREEMPT`。例如 `make qemu SCHED=prio PREEMPT=0 AGING_INTERVAL=0`。

### 测试有效性

`prtest` 的判据见 [`testing.md`](testing.md)。8 个有 bug 的变体：

| 变体 | 被哪些测试抓到 |
|---|---|
| 忽略优先级（所有进程进同一个队列） | `prio_order`、`prio_rr_equal`、`prio_preempt`、`prio_aging` |
| 优先级方向反了（数值大的先运行） | `prio_order`、`prio_preempt`、`prio_aging` |
| 声称抢占但唤醒时不抢占 | `prio_preempt`（"12 of 13 wakeups waited >= half a tick"） |
| `PREEMPT=0` 时仍然抢占 | `prio_nonpreempt`（"preempted in the middle of its slice 18 times"） |
| 声称有 aging 但不提升 | `prio_aging` |
| 运行后不恢复基础优先级 | `prio_aging`（"had priority 0 while running, expected its base priority 3"） |
| `setpriority` 不移动已在队列中的进程 | `prio_requeue` |
| 时间片结束时即使只有低优先级在等也让出 | `prio_order`（"was preempted 5 times although only lower priorities were waiting"） |

最后三个变体在第一版测试下**全部漏网**，于是补了三处判据：
- `prio_aging` 让低优先级进程报告自己运行时的优先级；
- 新增 `prio_requeue`，在子进程已经入队之后才改优先级；
- `prio_order` 要求最高优先级进程不被 PREEMPT。

另外，`TIMESLICE=4 AGING_INTERVAL=5` 下 `prio_rr_equal` 第一版失败：3 个同级进程各等 8 个 tick，超过了 aging 间隔，于是被提升并抢占正在运行的同级进程。这是 aging 的正确行为，测试的前提不成立，所以改成按参数选择进程数。

---

## mlfq：多级反馈队列（M4）

### 设计

`MLFQ_LEVELS` 层（默认 4），level 0 最高。每层一个 FIFO 队列，全部由一把锁保护。规则与 OSTEP 第 8 章一致：

1. **高层先运行**。一个进程就绪时，如果它所在的层比某个正在运行的进程高，就在那个 CPU 的下一个 tick 抢占（`should_preempt`）。`tick` 中也检查是否有更高层的进程在排队（boost 之后会出现）。
2. **同层轮转**。
3. **新进程从 level 0 开始**。
4. **配额**：
   - 第 k 层的配额是 `level_slice[k] = MLFQ_SLICE0 << k` 个 tick（默认 1/2/4/8）。
   - 进程在一层累计用完配额就降一层并记录 EV_DEMOTE，不管中间让出过几次 CPU。配额保存在 `p->se.slice_left`，入队时（包括睡眠后唤醒）**不**重置，只在换层时重新填满。所以"在时间片用完前主动 sleep"的进程无法赖在高层（防刷级）。
   - 最底层用完配额后重新填满，排到队尾。
5. **boost**：每 `MLFQ_BOOST` 个 tick（默认 50），所有进程回到 level 0，配额填满，并记录 EV_BOOST。这样 CPU 密集进程不会饿死，变成交互式的进程也能重新得到高优先级。

boost 的实现：
- `periodic` 持有队列锁，直接移动排队中的进程，并把全局 `boost_gen` 加 1。
- 正在运行或睡眠的进程不在队列里，框架不允许在持有队列锁时去拿 `p->lock`。这些进程在下一次 `tick` 或 `enqueue` 时（都持有 `p->lock`）发现自己记录的 `gen` 落后，再回到 level 0。

计时以 tick 为单位（框架的 tick 记账）。总是在 tick 到来之前就睡下的进程永远不会被记账；防住这一点需要更细粒度的计时（例如在 RUN 与停止时读 `time` CSR），作为局限写进报告。

加锁：`p->lock → rq`。排队进程的层级和配额只在持有 `rq` 时修改。

### 与课件要求的对应

| 课件要求 | 实现 |
|---|---|
| 多个优先级队列，时间片随层级递增 | `MLFQ_LEVELS` 层，`level_slice[k] = MLFQ_SLICE0 << k` |
| 新进程进入最高优先级队列 | `mlfq_proc_init`：level 0 |
| 用完时间片降级 | `mlfq_tick`：配额用完 → `level++`，EV_DEMOTE |
| I/O 密集进程保持高优先级 | 睡眠不消耗配额。I/O 进程很少被 tick 记账，所以停留在高层（`mlfq_io_stay` 验证） |
| 防止饥饿 | 周期性 boost |
| 防止进程通过主动让出 CPU 刷优先级 | 配额跨睡眠累计（`mlfq_gaming` 验证） |
| 高优先级就绪时抢占 | `should_preempt` + `tick` 中检查 |

### 参数

`MLFQ_LEVELS`（≤ 8）、`MLFQ_SLICE0`、`MLFQ_BOOST`（0 = 不 boost）。例如 `make qemu SCHED=mlfq MLFQ_LEVELS=3 MLFQ_SLICE0=2 MLFQ_BOOST=40`。

### 开发中发现的问题

1. **boost 死循环（真实 bug）**：
   - 第一版 boost 把每一层（包括 level 0）的进程都摘下来再追加到 level 0 队尾。遍历 level 0 时，有两个及以上的进程就会无限循环：A 摘下追加到 B 之后，B 的 `next` 又指向 A。
   - 这发生在 clockintr 中，持有队列锁、关中断，整个内核挂死，Ctrl-P 都没有反应。
   - 真实策略只有在 boost 那一刻 level 0 有 ≥2 个排队进程时才会触发，第一版 6 个测试都没覆盖到。是"从不降级"的变异体让所有进程都待在 level 0，才让它每次都发生。当时用 QEMU monitor（Ctrl-A c，`info registers`）取 PC，再用 `addr2line` 定位到 `mlfq_periodic`。
   - 修复：level 0 的进程原地更新。回归测试：`mlfq_boost` 中加 3 个每个 tick 都醒来的 I/O 进程。旧代码作为变异体 `mboostloop` 保留，在这个测试上挂住（评分时按超时判 FAIL）。
2. **测试库的误报**：
   - `trace_check_runs` 原来把一个进程的任意事件都算作"见过"。
   - 如果 trace 开始时某进程正在运行，它在第一次停止之前先出现了 EV_DEMOTE（或 prio 下的 EV_PRIO），之后的停止事件就被误判为"没有运行就停止"。
   - 修复：只看 RUN 和停止事件。

### 测试有效性

`mlfqtest` 的判据见 [`testing.md`](testing.md)。10 个有 bug 的变体全部被抓到：

| 变体 | 被哪些测试抓到 |
|---|---|
| 唤醒时重新填满配额（可刷级） | `mlfq_gaming`（"only sank to level 1 (bottom 3)"） |
| 新进程放在最底层 | `mlfq_new_top`、`mlfq_demote`、`mlfq_bottom_rr` |
| 从不降级 | 全部 6 个 |
| 声称有 boost 但不做 | `mlfq_boost`（"only 0 boosts in 107 ticks"） |
| boost 只移动排队中的进程（运行/睡眠的不回 level 0） | `mlfq_boost` |
| 不按层级抢占 | `mlfq_io_stay`（"72 of 73 wakeups waited ... max 7.0 ticks"） |
| 最底层不轮转 | `mlfq_bottom_rr` |
| 所有层配额相同（但声称 1/2/4/8） | `mlfq_demote`、`mlfq_bottom_rr` |
| 一次降两层 | `mlfq_demote`、`mlfq_boost` |
| 旧的 boost 实现（死循环） | `mlfq_boost`（超时） |

"最底层不轮转"一开始漏网，于是新增了 `mlfq_bottom_rr`。
