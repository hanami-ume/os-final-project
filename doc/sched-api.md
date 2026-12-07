# 调度框架接口（草案 v0）

> 状态：**v1，已冻结（M2）**。M1 实现，M2 用 RR（显式 FIFO 队列）和一个临时 FIFO 策略验证：两者都无需修改接口。此后修改接口需框架负责人评审。
>
> 代码：`kernel/sched.h`（策略接口）、`kernel/schedinfo.h`（用户态可见的观测结构）、`kernel/sched_core.c`（框架）、`kernel/sched_param.h`（可调参数）、`kernel/sched_orig.c`（基线策略，也是最小的策略示例）。

设计原则：**框架负责机制，策略只负责"谁在队列里、下一个选谁"**。

- 框架（`kernel/sched_core.c`）拥有：`scheduler()` 主循环、`yield()` / `sleep()` / `wakeup()` / `fork` 等状态转换点、时钟钩子、记账、trace、观测系统调用。
- 策略（`kernel/sched_<name>.c`）只实现 `struct sched_policy` 中的回调，不直接修改 `p->state`，不自己记账。
- 测试只通过观测接口（§4）看系统，不读策略内部数据结构。因此不同的队列实现（扫描数组、链表、位图、每 CPU 队列）可以用同一套测试评测。

## 1. 策略接口

完整定义见 `kernel/sched.h`。回调一览：

| 回调 | 必须实现 | 调用时机 | 调用时持有的锁 |
|---|---|---|---|
| `init()` | 否 | 启动时在 CPU0 上调用一次（第一个进程创建之前） | 无 |
| `proc_init(p, parent)` | 否 | 新进程分配时；框架已把 `prio/base_prio` 设为 `prio_default`、`level` 设为 0、`slice_left` 设为 `timeslice`；`parent` 为 0 表示第一个进程 | `p->lock` |
| `enqueue(p, flags)` | **是** | `p` 刚变成 RUNNABLE；`flags` 为 `ENQ_NEW/ENQ_WAKEUP/ENQ_PREEMPT/ENQ_YIELD` | `p->lock` |
| `dequeue(p)` | 否 | 把 RUNNABLE 的 `p` 从队列移走（迁移等） | `p->lock` |
| `pick_next(cpu)` | **是** | 为 `cpu` 选下一个进程并**从队列摘下**；无则返回 0 | 无 |
| `tick(cur)` | **是** | 当前 CPU 时钟中断、`cur` 正在运行；返回 1 表示让出 CPU | `cur->lock` |
| `should_preempt(cur, newp)` | 否 | `newp` 刚变成 RUNNABLE，对每个正在运行的 `cur` 询问是否抢占 | `newp->lock` |
| `periodic(now)` | 否 | CPU0 每 tick 一次（aging、boost） | 无 |
| `steal(cpu, &victim)` | 否 | 本地 `pick_next` 返回 0 后调用，语义同 `pick_next`；把被偷的 CPU 写入 `*victim`（框架记入 EV_STEAL 的 arg） | 无 |
| `idle(cpu)` | 否 | 仍然无事可做、CPU 将要 `wfi` 之前调用。返回 1 表示可能有活了，调度循环再找一遍；返回 0 则睡到下一个中断。用来先轮询一会儿再睡（没有 IPI 能叫醒睡着的 CPU） | 无 |
| `setprio(p, prio)` | 否 | `setpriority` 系统调用；不实现则该调用返回 -1 | `p->lock` |
| `params(out)` | 否 | 导出参数；`policy/ncpu/tick_interval` 由框架填写，其余初始为 0 | 无 |

策略对象的命名约定：`struct sched_policy sched_<name>`，对应文件 `kernel/sched_<name>.c`，用 `make SCHED=<name>` 选择。

`struct proc` 中新增两组字段，都由 `p->lock` 保护：

- `p->se`（`struct sched_entity`）：**策略私有**，框架只负责初始化，并把 `prio/base_prio/level` 通过 `getpinfo` 导出。包括 `prio`、`base_prio`、`level`、`slice_left`、`cpu_hint`、`on_rq`、`rq_next/rq_prev`（显式队列链表）、`priv[4]`（其他私有数据）。
- `p->acct`（`struct sched_acct`）：**框架记账**，策略不得修改。

`struct cpu` 中新增 `need_resched`（抢占请求）和 `stat`（`struct cpustat`）。

`prio` 和 `level` 同时也通过 `getpinfo` 导出，作为测试判断依据。语义约定：**`prio` 数值越小优先级越高；`level` 0 为最高级**。

## 2. 框架钩子点（对应上游代码位置）

| 状态转换 / 事件 | 上游位置 | 框架动作 |
|---|---|---|
| USED → RUNNABLE（第一个进程） | `proc.c: userinit` | 初始化策略字段，`enqueue(p, ENQ_NEW)` |
| USED → RUNNABLE（fork） | `proc.c: kfork`（`np->state = RUNNABLE`） | 同上；然后 `should_preempt(cur, np)` |
| RUNNABLE → RUNNING | `proc.c: scheduler` | `pick_next` / `steal` → 加锁复查 → trace RUN → swtch |
| RUNNING → RUNNABLE（时钟） | `trap.c: usertrap / kerneltrap` 中 `which_dev == 2` → `sched_clock()` | `runticks++` → `tick(cur)` 返回 1 或本 CPU `need_resched` 时，`sched_yield(ENQ_PREEMPT)`；没有进程在运行时记为 idle tick |
| RUNNING → RUNNABLE（主动） | `proc.c: yield` → `sched_yield(ENQ_YIELD)` | 目前内核中没有调用者，预留 |
| RUNNING → SLEEPING | `proc.c: sleep` | trace SLEEP（不入队） |
| SLEEPING → RUNNABLE | `proc.c: wakeup`、`kkill` | `enqueue(p, ENQ_WAKEUP)`；`should_preempt` |
| RUNNING → ZOMBIE | `proc.c: kexit` | trace EXIT（不入队） |
| 全局周期维护 | `trap.c: clockintr` 中 `cpuid() == 0` 分支 | `periodic(ticks)` |

注意：

- **每个 hart 都会收到时钟中断，但只有 CPU0 更新 `ticks`**。因此"当前进程用掉一个 tick"的记账和 `tick()` 必须放在 trap 路径（每个 CPU 都会执行），不能放在 `clockintr` 的 `cpuid()==0` 分支里。
- 上游 `sleep` 已拆成 `sleep_prepare(chan)` + `sleep()`；`wakeup` 可能在进程还没真正 SLEEPING 时清掉 `p->chan`，此时进程不会入队（它还在 RUNNING）。框架只在**确实发生 SLEEPING → RUNNABLE** 时调用 `enqueue`。
- `kkill` 会把 SLEEPING 进程直接置为 RUNNABLE，同样是入队点，不能漏。
- RUNNABLE 状态的进程被 kill 不需要特殊处理：它仍在队列中，被选中运行后在返回用户态时退出。

## 3. 加锁约定

| 回调 | 调用时持有 | 策略内部允许 |
|---|---|---|
| `enqueue` / `dequeue` / `setprio` | `p->lock` | 获取**自己的**队列锁，返回前释放 |
| `tick` | `cur->lock` | 只修改 `cur` 的字段；可以获取自己的队列锁 |
| `pick_next` / `steal` | 无 | 获取队列锁；**同一时刻最多持有一把队列锁** |
| `idle` | 无（中断关闭） | 可以开中断等待，但返回前必须关回去；最好不加锁 |
| `periodic` | 无 | 逐个 `acquire(&p->lock)`；如需队列锁，按 `p->lock → rq_lock` 的顺序 |
| `should_preempt` | `newp->lock` | 只读 `cur` 的 `prio`/`level`（允许读到略旧的值） |

全局唯一的锁顺序：**`p->lock` → 队列锁**。任何代码都**不允许持有队列锁时再去获取 `p->lock`**。

### 为什么与课件"先全局锁、后进程锁"相反

xv6 的 `yield()`、`wakeup()`、`kfork()` 在把进程置为 RUNNABLE 时本来就持有 `p->lock`，而 `sched()` 要求调用时只持有 `p->lock` 一把锁（`noff == 1`）。顺着这个现状约定 `p->lock → rq_lock`，入队点无需改造，改动最小、最不容易出错。

代价是：`pick_next` 摘下进程后要先释放队列锁，再获取 `p->lock`。中间这段时间进程已不在任何队列中，其他 CPU 无法再选中它，因此不会被重复运行；框架拿到 `p->lock` 后还会复查 `state == RUNNABLE` 作为防御。

如果最终决定严格按课件的顺序，则需要改造 `yield`/`wakeup`/`kfork`/`kkill` 的加锁方式，这将作为 M4 的备选方案评估。

### 为什么不会出现两个 CPU 同时运行同一进程

进程 A 在 CPU0 上 yield 时会被入队，但 CPU0 直到 `swtch` 回到调度器之后才释放 `A->lock`。CPU1 即使立刻从队列中摘到 A，也必须先获得 `A->lock` 才能切换到 A，因此一定在 A 的上下文保存完成之后。这正是"`p->lock` 必须跨越 `swtch`"的原因。

## 4. 观测接口（系统调用）

测试只依赖以下接口。策略不能修改它们的语义；所有统计由框架在固定位置记录。

```c
struct pinfo {
  int pid;
  int state;          // 与 enum procstate 一致
  int prio, base_prio, level;
  int last_cpu;
  uint64 runticks;    // 处于 RUNNING 时经历的 tick 数（任意 CPU）
  uint64 waitticks;   // 处于 RUNNABLE 时经历的 tick 数（由 CPU0 统计）
  uint64 nsched;      // 被调度运行的次数
  uint64 npreempt;    // 被时钟/抢占剥夺 CPU 的次数
  uint64 migrations;  // 相邻两次运行不在同一 CPU 的次数
  uint64 ctime;       // 创建时的 ticks
  uint64 first_run;   // 第一次运行时的 ticks（响应时间 = first_run - ctime）
  char name[16];
};

struct cpustat {
  uint64 picks;       // 选中进程次数
  uint64 idle_ticks;  // 空闲 tick 数
  uint64 steals;      // 成功偷取次数
  uint64 rq_spins;    // 队列锁自旋次数（衡量锁竞争）
};

struct sched_params {
  char policy[16];
  int ncpu;
  int tick_interval;     // 每 tick 的时钟周期数
  int timeslice;         // RR / Priority 的时间片（tick）
  int nlevels;           // MLFQ 级数
  int level_slice[8];    // MLFQ 各级时间片
  int boost_interval;    // MLFQ boost 周期（tick），0 表示无
  int aging_interval;    // aging 周期（tick），0 表示关闭
  int prio_min, prio_max, prio_default;
  int preemptive;        // 是否抢占式
  int percpu;            // 是否每 CPU 一个就绪队列
  int steal;             // 空闲 CPU 是否从其他 CPU 偷取
  int wake_affine;       // 唤醒时是否放回上次运行的 CPU
  int idle_poll;         // 空闲 CPU 睡下前轮询的时钟周期数，0 表示不轮询
};

struct sched_event {     // trace 事件
  uint64 tick;
  uint16 cpu;
  uint16 type;           // EV_RUN, EV_PREEMPT, EV_SLEEP, EV_WAKE, EV_EXIT, EV_STEAL, EV_DEMOTE, EV_BOOST, EV_PRIO
  int pid;
  int arg;               // 视 type 而定：新优先级/级别/来源 CPU 等
};

int getpinfo(int pid, struct pinfo *buf, int n); // pid==0：所有进程（最多 n 个）；否则只返回该进程。返回条数，失败 -1
int getschedstat(struct cpustat *buf, int n);    // 返回在线 CPU 数（最多 n）
int getschedparams(struct sched_params *out);
int schedtrace(struct sched_event *buf, int n);  // 导出并清空 trace，返回条数；溢出时返回 -1
int schedtrace_ctl(int cmd);                     // TRACE_OFF 停止；TRACE_ON 清空并开始；TRACE_DROPPED 返回丢弃的事件数
int setpriority(int pid, int prio);
int getpriority(int pid);
```

结构体的准确定义以 `kernel/schedinfo.h` 为准（上面是摘要）。

trace 是内核中 8192 条的 FIFO，用一把单独的自旋锁保护；满了以后新事件被丢弃并计数（`TRACE_DROPPED`），因此测试可以判断 trace 是否完整。trace 默认关闭，测试需要时打开。事件同时记录全局 tick 和 `time` CSR（10 MHz）。

**trace 顺序保证**：一次运行区间的结束事件（PREEMPT/YIELD/SLEEP/EXIT）在 `p->lock` 保护下、`swtch` 之前记录；下一次 RUN 在另一个（或同一个）CPU 拿到 `p->lock` 之后记录。所以对同一个 pid，缓冲区中的顺序就是真实的发生顺序，`trace_check_runs()` 可以据此检查"同一进程不会同时在两个 CPU 上运行"。

策略可以调用 `sched_trace(EV_DEMOTE/EV_BOOST/EV_PRIO/EV_POLICY, p, arg)` 记录自己的事件。

## 4.1 cpupin（任务一整合时加入）

`cpupin(cpu)`（系统调用 39，来自 lock lab 的 `kalloctest`/`rwlktest`）把当前进程固定在 `cpu % ncpu` 号 CPU 上：设置 `p->pincpu` 后 `sched_yield(ENQ_YIELD)`，之后只在那个 CPU 上运行。各策略的处理：

| 策略 | 做法 |
|---|---|
| `orig` | `pick_next` 扫描进程表时跳过 `pincpu` 不是本 CPU 的进程 |
| `percpu` | `enqueue` 直接放进 `pincpu` 的队列；`steal` 跳过被固定的进程（整层都被固定时试下一层） |
| `rr`、`prio`、`mlfq` | 策略本身不认 `pincpu`（全局队列）。由框架兜底：`scheduler()` 拿到一个固定在别的 CPU 上的进程时，用 `enqueue(p, ENQ_YIELD)` 还给策略并继续挑下一个；进程保持 RUNNABLE，`rq_since` 不变（等待时间照常累计）；连续还回 `NPROC` 次（本 CPU 没有别的可运行进程）就 `wfi` 等中断，避免空转抢队列锁 |

新写的策略不需要处理 `pincpu`，框架会兜底；处理了（像 `orig`、`percpu` 那样）只是更高效。调度测试（`grade-lab-sched`）不使用 `cpupin`。

## 5. 编译配置

```
make qemu SCHED=rr CPUS=1
make qemu SCHED=prio PREEMPT=0          # 非抢占优先级
make qemu SCHED=mlfq TICK_INTERVAL=100000
```

`SCHED` 不区分大小写，另有别名 `PR`=`prio`、`MC`=`percpu`；名字不存在时 make 报错并列出可用策略。Makefile 将 `SCHED` 转换为 `-DSCHED_POLICY=sched_<name>` 并只链接对应的策略文件。各策略的可调参数集中定义在 `kernel/sched_param.h`，并通过 `getschedparams` 导出，**测试不得写死参数**。

## 6. M1 中已决定的问题

- `tick()` 调用时**持有** `cur->lock`。
- `waitticks` 用时间戳求差：变成 RUNNABLE 时记 `rq_since`，被选中时累加 `ticks - rq_since`；`getpinfo` 对仍在等待的进程补上当前这段。
- 抢占请求用**每 CPU** 的 `need_resched`，由 `check_preempt()` 设置，在该 CPU 下一个 tick 生效，被选中运行新进程时清零。
- 提供 `rq_lock()`（统计自旋次数到 `cpustat.rq_spins`）、`rq_unlock()`、`rq_trylock()`。策略的队列锁应当使用它们，否则锁竞争不会被统计。
- `params.timeslice == 0` 表示策略不按时间片轮转（如非抢占优先级），L1 的 `progress` 测试会跳过。

## 7. 写一个新策略

1. 新建 `kernel/sched_<name>.c`，定义 `struct sched_policy sched_<name>`，至少实现 `enqueue`、`pick_next`、`tick`，最好实现 `params`。可以复制 `sched_orig.c` 作为起点。
2. 不要修改 `p->state`、`p->acct`、`c->proc`；不要调用 `sched()`。
3. 遵守 §3 的加锁约定。
4. `make qemu SCHED=<name> CPUS=1`，在 xv6 中运行 `schedinfo`、`schedtest`。
5. `./grade-lab-sched -p <name>`（加 `--usertests` 跑回归）。
