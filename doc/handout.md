# Lab：xv6 进程调度

本实验对应武汉大学《操作系统设计及实践》实验八（进程调度），以及实验十任务 2 方案 A（每 CPU 多级反馈队列）。

你将在 xv6-riscv 的**可插拔调度框架**上实现 4 个调度策略：

| 任务 | 策略 | 文件 | 难度 | 分数 |
|---|---|---|---|---|
| 1 | 时间片轮转 RR | `kernel/sched_rr.c` | 简单 | 34 |
| 2 | 优先级调度（抢占/非抢占、静态/动态） | `kernel/sched_prio.c` | 中等 | 52 |
| 3 | 多级反馈队列 MLFQ | `kernel/sched_mlfq.c` | 中等 | 41 |
| 4 | 每 CPU MLFQ + 偷取 + 亲和性（实验十任务 2 方案 A） | `kernel/sched_percpu.c` | 难 | 69 |

另外，每个策略在 `CPUS=1` 和 `CPUS=3` 下都要通过上游的 `usertests`（`--usertests`，每个策略 10 分）。

框架已经写好：调度循环、状态转换、时钟中断钩子、记账、trace、观测系统调用，以及原版 xv6 行为的策略 `orig`。你只需要在每个策略文件里实现一组回调：**队列怎么组织、下一个运行谁、什么时候让出 CPU**。测试只通过观测接口看调度结果，不读你的数据结构，所以队列可以按你自己的方式写。

## 0. 准备

```bash
sudo apt-get install -y gcc-riscv64-linux-gnu qemu-system-misc   # Ubuntu / Debian
make qemu                       # 默认 SCHED=orig，可以直接运行
make qemu SCHED=rr CPUS=1       # 你的 RR（未实现时会 panic: sched_rr: enqueue not implemented）
```

`Ctrl-a x` 退出 QEMU。`SCHED` 可以是 `orig`、`rr`、`prio`（`PR`）、`mlfq`、`percpu`（`MC`），`CPUS` 默认 3。

在 xv6 里可以先试试：

```
$ schedinfo            # 当前策略和参数
$ schedviz             # 跑一个负载，打印各 CPU 的时间线、进程表、CPU 表
$ schedviz mixed       # CPU 密集 + I/O 密集混合
$ schedtest            # L1 不变量测试（与策略无关）
```

### 要读的东西

1. [`doc/sched-api.md`](sched-api.md)：框架的契约。每个回调的语义、调用时持有哪些锁、加锁顺序、trace 事件、观测系统调用。**写代码前完整读一遍。**
2. `kernel/sched.h`：`struct sched_policy`（回调表）和 `struct sched_entity`（每个进程归策略使用的字段：`prio`、`level`、`slice_left`、`on_rq`、`rq_next`/`rq_prev`、`priv[]`）。
3. `kernel/sched_orig.c`：一个完整的策略（没有队列，扫描进程表），可以对照它的结构。
4. `kernel/sched_core.c`：框架本身。重点看 `scheduler()`、`sched_make_runnable()`、`sched_clock()`，理解你的回调在什么时候被调用。
5. [`doc/testing.md`](testing.md)：每个测试的判据。**测试失败时先看这里**，判据写得很具体。
6. [`doc/tools.md`](tools.md)：`schedviz` 和宿主机上的对比工具。

### 加锁规则（最容易出错的地方）

```
p->lock  ->  就绪队列锁
```

- `enqueue`、`dequeue`、`tick`、`setprio` 被调用时**已经持有 `p->lock`**，可以在里面拿队列锁。
- `pick_next`、`periodic`、`steal` 被调用时**不持有任何 `p->lock`**，而且**持有队列锁时绝不能去拿 `p->lock`**，否则与前者形成环，死锁。
- 同一时刻最多持有一把队列锁（任务 4 有多把）。
- 队列锁用 `rq_lock()`/`rq_unlock()`，它们会统计锁竞争（`getschedstat` 的 `rq_spins`）。

课件写的是"先全局锁后进程锁"，框架选择了相反的顺序，原因见 `sched-api.md` §3。报告里可以讨论。

### 调试

- 测试失败时，大多数测试会自动打印出问题那一段的**调度时间线**（哪个 CPU 在哪个 tick 运行了谁）。
- `./grade-lab-sched -v` 显示 QEMU 输出；有失败的 suite 的完整输出保存在 `grade-<suite>.out`。
- xv6 里按 `Ctrl-P` 打印进程表。
- 内核 `panic` 时评分脚本会直接报出 panic 信息，不会等到超时。
- 单独运行一个测试：`rrtest rr_fair`、`smptest smp_steal` 等；不带参数运行全部适用的测试。
- `printf` 会改变调度时序。调试输出尽量在测试结束后打印，或用 trace（`sched_trace`）。

## 1. 任务 1：RR（`kernel/sched_rr.c`）

一个全局 FIFO 就绪队列，一把锁：

- 进程变为可运行（新建、唤醒、时间片用完、主动让出）时放到队尾，时间片重置为 `TIMESLICE`（默认 2 tick）。
- `pick_next` 取队头。
- 每个 tick 当前进程时间片减 1；减到 0 时 `tick` 返回 1，框架会把它以 `ENQ_PREEMPT` 重新入队。
- 睡眠前没用完的时间片不保留：醒来时给满时间片。

课件要求"调度器从上次运行位置的下一个开始扫描"，FIFO 队列天然满足，而且更强：任何进程都不会在其他可运行进程各运行一次之前运行两次（`rr_order` 检查这一点）。

测试 `rrtest`（`CPUS=1`）：`rr_slice`（每次运行恰好一个时间片）、`rr_fair`（CPU 时间平均分配）、`rr_order`（严格轮转）、`rr_sleep_reset`（醒来后时间片是满的）。评分时还会用 `TIMESLICE=4` 再跑一遍，**不要把 2 写死**。

```bash
./grade-lab-sched -p rr
```

## 2. 任务 2：优先级调度（`kernel/sched_prio.c`）

数值越小优先级越高，范围 `[PRIO_MIN, PRIO_MAX]`（默认 0–19），新进程为 `PRIO_DEFAULT`（10），不继承父进程。系统调用 `setpriority(pid, prio)`/`getpriority(pid)` 已经由框架实现，它们调用你的 `setprio` 回调。

- 总是运行最高优先级的可运行进程；同优先级的进程按 FIFO 轮转，每次一个时间片。
- 时间片用完时，只有存在同级或更高级的等待进程才让出 CPU。
- **抢占**（`PREEMPT=1`，默认）：新变为可运行的进程优先级更高时，抢占正在运行的进程。xv6 没有处理器间中断，抢占在那个 CPU 的下一个 tick 生效：实现 `should_preempt`，框架会给对应 CPU 做标记。
- **非抢占**（`PREEMPT=0`）：不因优先级抢占，当前进程用完时间片（或睡眠、退出）才让出。
- **aging**（`AGING_INTERVAL=n`，默认 10）：每 n tick，在队列里等了至少 n tick 的进程优先级提高 1 级（`periodic` 回调，每次用 `sched_trace(EV_PRIO, p, 新优先级)` 记录）；运行时恢复为基础优先级。`AGING_INTERVAL=0` 是静态优先级，低优先级进程会饿死，测试也会检查这一点。
- 改变一个正在排队的进程的优先级时，队列必须保持一致。

测试 `prtest`（`CPUS=1`），评分时跑 4 个配置：默认、`PREEMPT=0`、`AGING_INTERVAL=0`、`TIMESLICE=4 AGING_INTERVAL=5`。

提示：每个优先级一个 FIFO 队列，再加一个"哪些队列非空"的位图，`pick_next` 是 O(1) 的。

## 3. 任务 3：MLFQ（`kernel/sched_mlfq.c`）

规则（OSTEP 第 8 章）：

1. 高层先于低层运行；新变为可运行的进程层级更高时抢占当前进程。
2. 同层轮转。
3. 新进程在最高层（level 0）。
4. 第 k 层的配额是 `MLFQ_SLICE0 << k` tick（默认 1/2/4/8）。在一层用完配额就降一层，**中间睡眠多少次都不重置**：否则进程可以在配额用完前睡一下，永远留在最高层（`mlfq_gaming` 测的就是这个）。最底层用完后重新给配额；有同层或更高层的进程在等才排到队尾让出 CPU，否则继续运行（与任务 2 相同，避免无谓的切换；任务 4 的 `smp_local_preempt` 会检查）。
5. 每 `MLFQ_BOOST` tick（默认 50）把**所有**进程移回 level 0，包括正在运行和睡眠的。

降级要记录 `sched_trace(EV_DEMOTE, p, 新层级)`，boost 要记录 `sched_trace(EV_BOOST, 0, 0)`：测试在 trace 上检查规则。

测试 `mlfqtest`（`CPUS=1`），评分时还用 `MLFQ_LEVELS=3 MLFQ_SLICE0=2 MLFQ_BOOST=40` 跑一遍；`smptest` 的部分测试在 `CPUS=3` 下跑。

提示：boost 需要修改正在运行或睡眠的进程，而 `periodic` 持有队列锁时不能拿 `p->lock`。存根文件里给了一种思路。

## 4. 任务 4：每 CPU MLFQ（`kernel/sched_percpu.c`，实验十任务 2 方案 A）

课件要求：

| # | 要求 |
|---|---|
| ① | **Per-CPU 就绪队列**：每个 CPU 一套 3–4 级队列，独立的锁 |
| ② | **队列级联与时间片**：高优先级时间片短，低优先级长；新进程进最高级 |
| ③ | **降级与防饿死**：用完时间片降级；定期全部提升 |
| ④ | **多核负载均衡**：本地队列全空时，安全地从其他 CPU 偷取高优先级进程 |
| ⑤ | **缓存亲和性**：唤醒时优先放回上次运行的 CPU |

单个 CPU 内的规则与任务 3 相同，`CPUS=1` 时必须通过全部 `mlfqtest`。多核部分：

- fork 出的新进程放到负载最轻的 CPU；唤醒的进程放回 `p->acct.last_cpu`（`PCPU_AFFINITY=0` 时放到负载最轻的 CPU）；被抢占、让出的进程留在当前 CPU。
- 抢占只发生在本 CPU：进入 CPU i 队列的进程只和 CPU i 上正在运行的进程比较。
- 偷取（`PCPU_STEAL=1`）：本地队列全空时框架调用 `steal`，偷来的进程应当是受害者队列里层级最高的。
- **任何时刻最多持有一把队列锁**：两个 CPU 互相偷取时各拿自己的锁再去拿对方的，就会死锁。其他 CPU 无锁读取的计数器用 `__atomic_load_n`/`__atomic_store_n`。
- **xv6 没有 IPI**：空闲 CPU 在 `wfi` 里一直睡到自己的下一个时钟中断（约 100 ms），即使这期间有进程放进了它的队列。想一想放到空闲 CPU 上的进程会怎样，再看看可选回调 `idle` 和参数 `PCPU_POLL`。`smp_forkwait`、`smp_idle_poll` 两个测试（以及 3 核下的 `usertests`）会暴露这个问题。

测试 `smptest`（`CPUS=2`、`3`），评分时还跑 3 级队列的配置和 `PCPU_STEAL=0 PCPU_AFFINITY=0`（不适用的测试自动跳过）。每个测试的判据见 `testing.md` 的 L3 一节。

## 5. 评分

```bash
./grade-lab-sched                     # 全部策略
./grade-lab-sched -p rr,prio          # 指定策略
./grade-lab-sched mlfq-l2             # 只跑名字匹配的 suite
./grade-lab-sched --usertests -p rr   # 加上上游 usertests（慢）
./grade-lab-sched --list              # 列出 suite、测试和分数
make grade                            # 同 ./grade-lab-sched
```

每个策略都要先通过 L1 不变量测试（`schedtest`，`CPUS=1` 和 `3`）：记账、不丢进程、不让同一个进程在两个 CPU 上同时运行、kill 正常等。L1 不过，后面的测试往往也没有意义。

QEMU 下的时序不完全确定。测试的阈值都留了余量，正确的实现应当每次都通过；如果某个测试时过时不过，多半是实现里有真正的竞争或边界情况，用 `-v` 和失败时打印的时间线去找。

**不要修改**：`kernel/sched_core.c`、`kernel/sched.h`、`user/` 下的测试、`grade-lab-sched`。评测时会用原始版本替换。每个策略文件里的 `params` 回调也不要改：测试据此决定预期值。

## 6. 报告

建议包括：

1. 每个策略的设计：数据结构、每个回调做什么、加锁方式。
2. 课件思考题（实验八）：
   - xv6 的上下文包含哪些内容，保存在哪里？
   - 除了主动 `yield`，进程还会在什么情况下放弃 CPU？
   - `sleep` 和 `exit` 的过程有何不同？
   - 为什么 `p->lock` 必须跨越 `swtch`？
   - 为什么 `sched()` 要保存并恢复 `intena`？
   - 原版调度是抢占还是非抢占？是严格轮转吗？
   - 如何避免多个 CPU 同时选中并运行同一个进程？
3. 本实验的问题：
   - 框架的加锁顺序是 `p->lock → 队列锁`，课件是"先全局锁后进程锁"。各有什么代价？
   - MLFQ 的 boost 周期取大取小各有什么影响？配额"跨睡眠累计"解决了什么问题，还留下了什么漏洞（提示：按 tick 记账）？
   - 任务 4：偷队头还是队尾？为什么持有一把锁就够？没有 IPI 时，空闲 CPU 应该怎么做？亲和性和负载均衡冲突时如何取舍？
4. 对比实验数据。在宿主机运行：

   ```bash
   tools/sched-compare                       # 各策略同一负载的对比表
   tools/sched-compare -w mixed -c 3
   ```

   用法见 `tools.md`。可以比较响应时间、等待时间、迁移次数、锁竞争（`rq_spins`），以及 `PCPU_STEAL=0/1`、`PCPU_AFFINITY=0/1` 的差别。
5. 遇到的问题和定位过程。
