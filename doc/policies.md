# 调度策略设计说明

每个策略是 `kernel/sched_<name>.c` 中的一个 `struct sched_policy`（接口见 [`sched-api.md`](sched-api.md)），用 `make qemu SCHED=<name>` 选择。本文记录各策略的设计、与课件要求的对应关系，以及测试如何验证。

| 策略 | 文件 | 里程碑 | 状态 |
|---|---|---|---|
| `orig` | `kernel/sched_orig.c` | M1 | ✅ 基线 |
| `rr` | `kernel/sched_rr.c` | M2 | ✅ |
| `prio` | `kernel/sched_prio.c` | M3 | ✅ |
| `mlfq` | `kernel/sched_mlfq.c` | M4 | ✅ |
| `percpu` | `kernel/sched_percpu.c` | M5 | ✅（OS Lab 10 任务 2 方案 A） |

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

## percpu：每 CPU MLFQ（M5）

这一节同时是 OS Lab 10 任务 2 方案 A 的设计说明。要求逐条对照、验收演示见 [`lab10-task2.md`](lab10-task2.md)。

### 设计

**每个 CPU 一个 MLFQ**（`struct runqueue rqs[NCPU]`）：
- `MLFQ_LEVELS` 级 FIFO 队列（默认 4）、非空级位图 `nonempty`、排队数 `nr`，以及**自己的锁**。
- 结构体按 64 字节对齐，不同 CPU 的队列不共享 cache line。

单个 CPU 内部的规则与 `mlfq` 完全相同：
- 配额 `MLFQ_SLICE0 << k`；
- 跨睡眠累计，防止刷级；
- 用完降级；最底层轮转；
- 新进程在 level 0；
- 周期 boost。

所以 `CPUS=1` 时 `percpu` 必须通过全部 `mlfqtest`。

多核部分：

| 事件 | 放到哪个 CPU 的队列 |
|---|---|
| fork（`ENQ_NEW`） | 负载最轻的 CPU。负载 = 排队数 + 正在运行的 1 个；平局时优先当前 CPU，其次编号小的 |
| 唤醒（`ENQ_WAKEUP`） | 上次运行的 CPU（`p->acct.last_cpu`，缓存亲和性）；`PCPU_AFFINITY=0` 时为负载最轻的 CPU |
| 被抢占 / 主动让出 | 当前 CPU |

- **本 CPU 抢占**：
  - `should_preempt(cur, newp)` 只在 `newp` 进入的队列正是 `cur` 所在 CPU 的队列（`newp->se.cpu_hint == cur->acct.last_cpu`），并且 `newp` 层级更高时返回 1。
  - `tick` 也只看本 CPU 队列的最高非空级。
  - 全局队列的 `mlfq` 会让任何一个 CPU 让位，这里不会。
- **偷取**（`steal`，本地队列为空时由框架调用）：
  1. **不加锁**读各 CPU 的 `nr`、`nonempty`，选出受害者：任何有排队进程的 CPU。优先选最高非空级更高的，同级选排队更多的。
     - **空闲 CPU 上唯一的排队进程也偷**：那个 CPU 正睡在 `wfi` 里，要等到它自己的下一个时钟中断（最多一个 tick）才会去运行，而小偷现在就能运行。见下面"开发中发现的问题" 1。
  2. 只拿**受害者一把锁**，复查后摘下它最高非空级的**队尾**进程。这样拿到的是高优先级进程，而且是在那一级中最晚排队、最不可能马上在受害者上运行的那个。
  3. 把受害者编号写入 `*victim`，框架据此记录 EV_STEAL。
- **boost**：
  - CPU0 每 `MLFQ_BOOST` tick 把全局 `boost_gen` 加 1，然后**依次**锁住每个 CPU 的队列，把排队进程移回 level 0。
  - 正在运行或睡眠的进程在下一次 `tick` 或入队时通过 `gen` 赶上，与 `mlfq` 相同。
- **空闲 CPU**：
  - `pick_next` 先不加锁看 `nr`，为 0 就直接返回，避免空闲 CPU 在循环里反复抢别人要用的锁。
  - **先轮询再睡**（`idle` 回调，`PCPU_POLL`，默认 0.1 tick）：
    - 没有 IPI，CPU 一旦进了 `wfi`，就要等自己的下一个时钟中断才会发现新入队的进程，或去偷取。
    - 所以空闲 CPU 先在 `PCPU_POLL` 个时钟周期内不加锁地看各队列的 `nr`（关闭偷取时只看自己的），有进程就回到调度循环，超时才 `wfi`。
    - 轮询期间开中断。
    - 这与 Linux 虚拟机里的 haltpoll 是同一个思路：唤醒一个睡着的 CPU 代价高（这里是根本做不到），就先忙等一小会儿。
    - 只对**刚空闲**的 CPU 有效。CPU 空闲超过 `PCPU_POLL` 就睡下，之后只能靠它自己的 tick 或别的 CPU 偷取。这正好覆盖 fork 风暴这类"CPU 不断短暂空闲"的负载。见"开发中发现的问题" 2。

### 加锁

- 顺序仍是 `p->lock → 队列锁`，**任何时候最多持有一把队列锁**：
  - `enqueue`/`dequeue` 只拿目标队列的锁；
  - `steal` 先无锁选择、再只拿受害者的锁；
  - boost 逐个拿。
  
  因此不存在两个 CPU 互相等待对方队列锁的情况。
- `nr`、`nonempty` 只在持有本队列锁时写，用原子读写，其他 CPU 可以无锁读。读到旧值只会让一次决定晚一个 tick。
- `p->se.cpu_hint` 记录进程**最后一次被放入的队列**，只在 `enqueue` 中（持有 `p->lock`）修改：
  - `dequeue` 靠它找到队列；
  - 被偷走时它保持为受害者，所以并发的 `dequeue` 会在受害者队列上发现 `on_rq == 0`，什么也不做。

### 框架改动

- `steal` 回调改为 `steal(thief_cpu, &victim)`。原来 EV_STEAL 的 arg 用的是 `last_cpu`，对还没运行过的新进程是 -1，也不一定是被偷的队列。
- 新增可选回调 `idle(cpu)`：调度循环无事可做、准备 `wfi` 之前调用，返回 1 表示可能有活了，再找一遍。
- `struct sched_params` 新增 `percpu`、`steal`、`wake_affine`、`idle_poll`，测试据此决定哪些测试适用。`schedinfo` 会打印它们。
- 新参数 `PCPU_STEAL`、`PCPU_AFFINITY`（默认 1）和 `PCPU_POLL`（默认 `TICK_INTERVAL / 10` 个时钟周期，0 = 不轮询），用于对照实验。

### 参数

`MLFQ_LEVELS`、`MLFQ_SLICE0`、`MLFQ_BOOST` 与 `mlfq` 共用，另有 `PCPU_STEAL`、`PCPU_AFFINITY`、`PCPU_POLL`。例如：

```
make qemu SCHED=percpu CPUS=3 MLFQ_LEVELS=3 PCPU_STEAL=0
```

### 开发中发现的问题

1. **`usertests` 在 `CPUS=3` 下超时（真实 bug）**：
   - 第一版偷取规则不偷"空闲 CPU 上唯一的排队进程"，理由是"它自己马上会运行"。
   - 但 xv6 没有 IPI，空闲 CPU 睡在 `wfi` 里，要等到自己的下一个时钟中断（≈100 ms）才会运行。fork 又把新进程放到负载最轻的 CPU，往往正是一个空闲 CPU。
   - 于是 `twochildren`（1000 轮 fork 两个子进程再等待）每一轮都要等一两个 tick，10 分钟也跑不完。smptest 全部通过，因为它们都是秒级负载，看不出来。
   - 定位过程：
     1. Ctrl-P 看进程表：有一个 RUNNABLE 进程在空闲 CPU 的队列里等着，三个 CPU 都在 `scheduler` 的 `wfi`（QEMU monitor 取 PC）。
     2. 临时加了队列一致性检查，排除链表损坏。
     3. 两次 Ctrl-P 对比，发现进度其实在走，只是很慢。
   - 修复：任何排队进程都可以被偷，修改后 `twochildren` 8 秒通过。
   - 回归测试 `smp_forkwait`：
     - 100 轮 fork/exit/wait 必须在 20 tick 内完成。修复前 103 tick，修复后约 6 tick。
     - 加了空闲轮询（问题 2）之后，连续 fork 时子进程所在的 CPU 一直在轮询，会自己接走子进程，旧规则不再显出问题。所以又加了一段：每轮 fork 前先让父进程的 CPU 忙 0.2 tick，等那个 CPU 睡下。旧规则下子进程每次要等 0.8 tick，修复后接近 0。
     - 旧规则作为变异体保留。
2. **`usertests` 的 `reparent2` 在 `CPUS=3` 下偶发"fork failed"（真实 bug，修好问题 1 之后才暴露出来）**：
   - `reparent2` 循环 800 次：fork 一个子进程，子进程再 fork 两次后退出，留下 3 个孤儿交给 init 回收。init 回收得不够快，64 项的进程表就满了。
   - 定位过程：
     1. 在 `allocproc` 失败时临时打印进程表：约 55 个 ZOMBIE 等着 init 回收，init 自己是 RUNNABLE，已经降到 level 1–3。回收 `usertests` 这么大的进程映像本身就要不少 CPU，init 因此被降级。
     2. 对照：全局队列的 `mlfq` 完整跑 `usertests` 4/4 通过，`percpu` 失败约 2/7。单独跑 `usertests reparent2`，两者都会失败。触发条件之一是 `usertests` 先调用 `countfree()` 把内存全部 sbrk 一遍，自己写的复现程序加上这一步才能复现。
     3. 试验：让 init 永不降级，`percpu` 6/6 通过。所以问题出在"降了级的 init 等不到 CPU"。
     4. 抓 trace：CPU0 几乎整段时间都空闲，睡在 `wfi` 里。init 每次被唤醒，都排在忙碌 CPU 的队列里，要等大约 1 ms，直到那个 CPU 跑完手上的进程、进入调度循环把它偷走。全局队列里，任何一个刚空出来的 CPU 都能马上取到 init。
   - 试过但无效或更糟的修改：
     - 从空闲受害者偷队头而不是队尾：没有改善；
     - 唤醒时若上次的 CPU 空闲就放到唤醒者的 CPU：4/5；
     - 上次的 CPU 有更高层的进程排队时，改放到最空闲的 CPU：1/6，更糟。
   - 修复：空闲 CPU 先轮询再睡（见上面"设计"）。之后 `usertests reparent2` 单独跑 6/6、完整 `usertests` 连续 3 次通过（另见评分结果），耗时约 80 秒，与其他策略相当。
   - 回归测试 `smp_idle_poll`：
     - 一个子进程阻塞在管道上，它上次运行的 CPU 空闲。测试进程每轮写一个字节唤醒它，然后让自己的 CPU 忙 T（不到轮询窗口的一半）。
     - 有轮询时，子进程平均约 20 µs 就开始运行。去掉轮询时约 3.5–5.5 ms：要等测试进程阻塞，它的 CPU 去偷取。
     - 同时关闭偷取和亲和性时，这个测试不适用：唤醒的进程去负载最轻的 CPU，可能是早已睡下的那个，又没有别的 CPU 能偷，只能等它自己的 tick（实测约 70 ms）。
     - 写这个测试本身也踩了三个坑：
       1. 用"每次 `burn(1)` 后调用 `uptime()`"来标定忙等时长，系统调用的开销占了大头，T 少了 10 倍。
       2. 第一版每轮 fork 一个子进程，但 fork `smptest` 这么大的映像要约 4 ms，CPU 的空闲间隔超过了轮询窗口。
       3. 轮询只覆盖刚空闲的 CPU，测试开始时各 CPU 早已睡下。所以先用 hog 让所有 CPU 忙到同一个 tick 再开始，而且不等待回收 hog，否则等待本身就超过了窗口。
3. **EV_BOOST 与 DEMOTE 的顺序（`mlfq` 也有）**：
   - 原来 boost 先递增 `boost_gen`、再移动队列，最后才记录 EV_BOOST。
   - 多核时，另一个 CPU 上正在运行的进程可能恰好在这之间 tick，赶上新的 gen 回到 level 0，又立刻降到 level 1。于是在 trace 里，它的 DEMOTE 出现在 EV_BOOST **之前**，boost 之后的第一次降级变成了 1→2，`smp_boost` 偶发误报。
   - 修复：先记录 EV_BOOST，再让新的 gen 可见（`mlfq` 同样修改）。测试对与 boost 同一 tick、来自尚未看到 boost 的 CPU 的降级也做了容忍。
4. **测试的写法本身会放过 bug**（都是变异测试发现的）：
   - **亲和性**：`pause()` 的睡眠者每个 tick 都按进程表顺序被 CPU0 一起唤醒。"唤醒放到最空闲的 CPU"的错误实现恰好每次都把同一个进程放回同一个 CPU，比例检查通过。改为由测试进程逐个写管道唤醒，并改成**精确判据**：唤醒后在别的 CPU 运行，必须有 EV_STEAL。
   - **偷取顺序**：自然负载下，偷取会在 1 tick 内消除不平衡，受害者队列里很少同时有高、低层级的进程，"偷最底层"的错误实现查不出来。新增 `smp_steal_prio`，人为制造这种场景。
   - **fork 放置**：原来用"EV_STEAL 紧挨在 RUN 之前"判断是否偷来的，但两个事件之间可能插入别的 CPU 的事件。改为在回放中给进程打标记，并改用更直接的判据：子进程不经偷取就在父进程以外的 CPU 上第一次运行。
   - **抢占延迟看平均值不可靠**：`smp_local_preempt` 原来要求唤醒进程的平均等待 ≤ 1.5 tick。但 boost 之后的一段时间里，CPU 密集进程在 level 0、配额 1 tick，即使完全不抢占，平均等待也可能很低："不抢占"变体有一次平均只有 0.7 tick。改为只看"被唤醒时，它将运行的 CPU 上正在运行更低层进程"的那些唤醒，要求它们在下一个 tick 内运行。这仍不能每次都抓到"不抢占"变体：有时唤醒恰好与底层的轮转同步，每次只等约 1 tick（trace 中可以看到是配额用完的轮转，不是抢占）。
   - **trace 顺序的竞争造成误报**：EV_WAKE 在进程入队**之前**记录，EV_STEAL 在偷到**之后**记录。唤醒者正在等受害者的锁时，小偷偷走了一个低层进程。这时 trace 里那个高层进程看起来已经在受害者队列里，`smp_steal_prio` 因此偶发报"偷了低层"，在几个与偷取无关的变体上都出现过。改为不计偷取前 50 µs 内才变为 RUNNABLE 的进程，并要求"混杂"场景至少出现一次（不足 3 次时补跑，最多 8 轮：CI 上曾有一次 3 轮都没有出现）。
   - **"不抢占"变体等价**：只去掉 `should_preempt` 并不是 bug，因为 `tick` 本来就检查本 CPU 队列里有没有更高层的进程，延迟同样是一个 tick。真正的"不按层级抢占"要两处都去掉。
5. **`char` 在 RISC-V 上是无符号的**：测试回放中"未知层级 = -1"存在 `char` 里会变成 255，第一版因此误报。

### 测试有效性

`smptest` 的判据见 [`testing.md`](testing.md)。在 `CPUS=3` 下用下面的变体验证测试能抓到 bug：

| 变体 | 被哪些测试抓到（最后一轮） |
|---|---|
| 不偷取（`steal` 总是返回 0，但声称有偷取） | `smp_steal`（"no process was stolen"）、`smp_forkwait`、`smp_steal_prio` |
| 偷取时跳过所有 CPU（选不出受害者） | `smp_steal`、`smp_forkwait`、`smp_steal_prio` |
| 旧规则：不偷空闲 CPU 上唯一的排队进程（问题 1） | `smp_forkwait`（"children forked after a long idle waited 0.7 ticks on average"） |
| 偷最底层而不是最高层的进程 | `smp_steal_prio`（"3 of 23 steals did not take the highest-level process"）、`smp_steal` |
| fork 总是放在当前 CPU（只靠偷取分散） | `smp_balance`（"only 0 new processes were placed on another cpu"）、`smp_local_preempt` |
| 唤醒时放到最空闲的 CPU（无亲和性，但声称有） | `smp_affinity`（"4 woken processes ran on another cpu without being stolen"）、`smp_steal_prio` |
| 跨 CPU 抢占（`should_preempt` 不看 CPU） | `smp_local_preempt`（"56 of 131 preemptions ... were for nothing"） |
| 不按层级抢占（`should_preempt` 和 `tick` 都不抢占） | `smp_local_preempt`（"25 of 31 processes woken while a lower-level hog ran on their cpu waited more than 1.25 ticks"）。不是每次都能抓到，见问题 4 |
| boost 只处理 CPU0 的队列、不更新 gen | `smp_boost` |
| 不做 boost（但声称有） | `smp_boost`（"no boost found"） |
| 空闲 CPU 不轮询，但声称轮询（问题 2） | `smp_idle_poll`（"waited 4064 us on average (the waker's cpu was busy for 5000 us)"） |
| `tick` 看错 CPU 的队列（总看 CPU0） | `smp_local_preempt`（无谓抢占），**7 次里抓到 4 次** |

12 个变体中，11 个在最后一轮被抓到。

漏掉的 `tick` 看错队列：
- 唤醒时，`should_preempt` 已经由框架对**所有** CPU 检查过，并给正确的 CPU 置了 `need_resched`。`tick` 里的"本地有更高层进程就让出"只是后备。
- 所以这个变体只在 CPU0 的队列恰好有更高层进程、而别的 CPU 正好 tick 时才表现出来（无谓抢占），近乎等价变体。

`percpu` 在 `CPUS=1` 下还要通过全部 `mlfqtest`，因此 `mlfq` 的 10 个变体所对应的单核规则同样受到检查。

## 用第二套实现验证测试（M6）

变异测试只能说明测试能抓到参考实现的错误变体，不能说明**正确但写法不同**的实现也能通过。M6 在生成的 skeleton 上，只看讲义（`handout.md`）、存根和 `testing.md`，重新实现了全部 4 个策略（`tools/validation/`），并且故意用与参考实现不同的数据结构：

| 策略 | 参考实现 | 第二套实现 |
|---|---|---|
| `rr` | 单向 FIFO 链表 | 双向循环链表 |
| `prio` | 每个优先级一个 FIFO + 非空位图，O(1) 选择 | 一条无序链表（入队顺序），`pick_next` 扫描找最高优先级；`setprio` 不用移动队列 |
| `mlfq` | 每层一个 FIFO + 位图；boost 时把排队进程追加到 level 0 队尾 | 一条链表（入队顺序），扫描找最高层；boost 时只改层级，**顺序不变** |
| `percpu` | 每 CPU 每层一个 FIFO；受害者 = 最高非空层最高的 CPU，偷该层队尾 | 每 CPU 一条链表；受害者 = 排队最多的 CPU，偷它最高层的第一个 |

结果：`rr`、`prio` 第一次就满分（含 `usertests`，106/106）；`mlfq`、`percpu` 各暴露了一个**测试或讲义的问题**，修改后全部通过（`mlfq` 41/41，`percpu` 69/69，各连续两次）：

1. **`mlfq_io_stay` 判据过严**：I/O 进程醒来时 CPU 密集进程都在下层，于是这次唤醒被评判；但紧接着同一个 tick 发生了 boost，CPU 密集进程回到 level 0。第二套实现按原来的入队顺序排，它们排在 I/O 进程前面，I/O 进程等了一个配额（2 tick）。规则没有规定 boost 后的排队顺序（OSTEP 只说"移到最高层"），所以改为：唤醒和运行之间发生了 boost 的不评判。"不按层级抢占"变体仍然 50–66 次唤醒迟到，照样被抓到。
2. **讲义没有写出最底层配额用完时的规则**：第二套实现在最底层配额用完时总是让出 CPU，即使本 CPU 没有别的进程在等，于是被 `smp_local_preempt` 判为"无谓的抢占"（2–10 次）。这与测试要抓的"为别的 CPU 上的进程抢占"在 trace 上无法区分，测试不能放宽。改为在讲义和存根里写明规则（与优先级调度"同级或更高级在等才让出"一致），并在失败信息里提示这种可能。

另外，M6 的完整评分中 `smp_idle_poll`（M5）偶发失败一次（平均 1572 µs，阈值 1250 µs）。重复运行发现结果是双峰的：通常约 20 µs，约 1/15 的运行有几轮等满整个 5 ms。原因是测试的前提"子进程被唤醒到一个空闲 CPU"不总成立：宿主机抖动让子进程跑到了测试进程的 CPU 上，此后唤醒亲和性每次都把它送回这个忙碌的 CPU，其他 CPU 已空闲超过轮询窗口、睡在 `wfi` 里，直到下一个 tick 才有人把它偷走。测试改为用 `getpinfo` 检查每轮的前提，只评判前提成立的轮次（凑够 28 轮，最多 100 轮）。修改后 35 次运行（其中 15 次宿主机加压）全部通过；不轮询的变体仍被抓到（"in only 6 of 100 rounds ..."）。

另外，M6 的完整评分中 `smp_idle_poll`（M5 的测试）偶发失败一次（平均 1572 µs，阈值 1250 µs）。重复运行发现结果是双峰的：通常约 20 µs，约 1/15 的运行有几轮等满整个 5 ms。原因是测试的前提"子进程被唤醒到一个空闲 CPU"不总成立：宿主机抖动让子进程跑到了测试进程的 CPU 上，此后唤醒亲和性每次都把它送回这个忙碌的 CPU，其他 CPU 已空闲超过轮询窗口、睡在 `wfi` 里，直到下一个 tick 才有人把它偷走。测试改为用 `getpinfo` 检查每轮的前提，只评判前提成立的轮次（凑够 28 轮，最多 100 轮）。修改后 35 次运行（其中 15 次宿主机加压）全部通过；不轮询的变体仍被抓到（"in only 6 of 100 rounds ..."）。

最后一次完整评分中，第二套实现在 `smp_steal_prio` 上偶发 1 次"偷了低层"（39 次偷取中出现 1 次，之后重复运行 12 次均未复现）。它在持有受害者锁时才比较层级，不可能真的取错；这是 M5 已知的 trace 竞争（EV_WAKE/EV_PREEMPT 在入队前记录），只是 50 µs 的余量挡不住宿主机把持锁的 vCPU 挂起几毫秒。第二套实现在锁内扫描整条链表，持锁时间更长，所以更容易碰到。判据改为"取错的偷取 ×4 ≤ 混杂偷取"（混杂偷取不足 6 次时加轮）；`smp_steal` 允许 1 次例外。偷最底层的变体每次混杂偷取都取错（9/9），仍被抓到。

运行：

```bash
tools/mkskeleton /tmp/v && cp tools/validation/*.c /tmp/v/kernel/ && (cd /tmp/v && ./grade-lab-sched)
```

局限：第二套实现的作者此前读过参考实现，不是真正独立的。PLAN 中"一位未参与框架开发的同学独立实现并通过评测"仍需要真人完成。
