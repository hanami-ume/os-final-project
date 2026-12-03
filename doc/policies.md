# 调度策略设计说明

每个策略是 `kernel/sched_<name>.c` 中的一个 `struct sched_policy`（接口见 [`sched-api.md`](sched-api.md)），用 `make qemu SCHED=<name>` 选择。本文记录各策略的设计、与课件要求的对应关系，以及测试如何验证。

| 策略 | 文件 | 里程碑 | 状态 |
|---|---|---|---|
| `orig` | `kernel/sched_orig.c` | M1 | ✅ 基线 |
| `rr` | `kernel/sched_rr.c` | M2 | ✅ |
| `prio` | `kernel/sched_prio.c` | M3 | 待做 |
| `mlfq` | `kernel/sched_mlfq.c` | M4 | 待做 |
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
