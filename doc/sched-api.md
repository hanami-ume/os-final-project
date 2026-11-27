# 调度框架接口（草案 v0）

> 状态：**草案**。M2（RR）实现后根据体验修订并冻结。冻结后修改需框架负责人评审。

设计原则：**框架负责机制，策略只负责"谁在队列里、下一个选谁"**。

- 框架（`kernel/sched_core.c`）拥有：`scheduler()` 主循环、`yield()` / `sleep()` / `wakeup()` / `fork` 等状态转换点、时钟钩子、记账、trace、观测系统调用。
- 策略（`kernel/sched_<name>.c`）只实现 `struct sched_policy` 中的回调，不直接修改 `p->state`，不自己记账。
- 测试只通过观测接口（§4）看系统，不读策略内部数据结构。因此不同的队列实现（扫描数组、链表、位图、每 CPU 队列）可以用同一套测试评测。

## 1. 策略接口

```c
// kernel/sched.h

// enqueue 的原因
#define ENQ_NEW     1   // userinit / fork：第一次变成 RUNNABLE
#define ENQ_WAKEUP  2   // wakeup / kkill：SLEEPING -> RUNNABLE
#define ENQ_PREEMPT 3   // 时间片用完或被更高优先级抢占
#define ENQ_YIELD   4   // 主动 yield（预留，目前 xv6 中没有用户可见的 yield）

struct sched_policy {
  const char *name;

  void (*init)(void);

  // p 刚变成 RUNNABLE。调用时持有 p->lock。
  void (*enqueue)(struct proc *p, int flags);

  // p 不再需要留在队列中（如被迁移）。调用时持有 p->lock。可选。
  void (*dequeue)(struct proc *p);

  // 为 cpu 选出下一个要运行的进程，并把它从队列中摘下。
  // 调用时不持有任何 p->lock。没有可运行进程时返回 0。
  // 返回后框架会 acquire(&p->lock) 并再次检查 p->state == RUNNABLE。
  struct proc *(*pick_next)(int cpu);

  // 当前 CPU 的时钟中断，cur 正在运行。调用时持有 cur->lock。
  // 返回 1 表示需要重新调度（框架随后让 cur 让出 CPU）。
  int (*tick)(struct proc *cur);

  // newp 刚变成 RUNNABLE，是否应抢占正在运行的 cur。可选（默认不抢占）。
  // 抢占在 cur 所在 CPU 的下一个 tick 生效（xv6 无 IPI）。
  int (*should_preempt)(struct proc *cur, struct proc *newp);

  // 只在 CPU0 每个 tick 调用一次：aging、MLFQ boost 等全局维护。
  // 调用时不持有任何锁，需要时自行逐个 acquire(&p->lock)。可选。
  void (*periodic)(uint64 now);

  // 本地无进程可运行时尝试从其他 CPU 偷一个。语义同 pick_next。可选。
  struct proc *(*steal)(int thief_cpu);

  // 用户设置优先级。调用时持有 p->lock。可选（不支持则 setpriority 返回 -1）。
  int (*setprio)(struct proc *p, int prio);

  // 导出参数，供测试计算预期值。
  void (*params)(struct sched_params *out);
};

extern struct sched_policy *cur_policy;   // 由 Makefile 的 SCHED=xxx 选择
```

`struct proc` 中为策略预留的字段（策略私有，框架不解释）：

```c
  // 调度策略私有字段：由当前持有 p->lock 的代码访问
  int prio;            // 当前（动态）优先级，数值越小越高；不支持优先级的策略为 0
  int base_prio;       // 静态优先级
  int level;           // MLFQ 级别，非 MLFQ 为 0
  int slice_left;      // 剩余时间片（tick）
  int cpu_hint;        // 期望运行的 CPU（亲和性），-1 表示无
  struct proc *rq_next, *rq_prev;  // 显式队列链表指针
  int on_rq;           // 是否在某个就绪队列中
  uint64 sched_priv[2];// 其他私有数据
```

`prio` 和 `level` 同时也通过 `getpinfo` 导出，作为测试判断依据。语义约定：**`prio` 数值越小优先级越高；`level` 0 为最高级**。

## 2. 框架钩子点（对应上游代码位置）

| 状态转换 / 事件 | 上游位置 | 框架动作 |
|---|---|---|
| USED → RUNNABLE（第一个进程） | `proc.c: userinit` | 初始化策略字段，`enqueue(p, ENQ_NEW)` |
| USED → RUNNABLE（fork） | `proc.c: kfork`（`np->state = RUNNABLE`） | 同上；然后 `should_preempt(cur, np)` |
| RUNNABLE → RUNNING | `proc.c: scheduler` | `pick_next` / `steal` → 加锁复查 → trace RUN → swtch |
| RUNNING → RUNNABLE（时钟） | `trap.c: usertrap / kerneltrap` 中 `which_dev == 2` | 记账 → `tick(cur)` 返回 1 或有挂起的抢占请求时，`enqueue(cur, ENQ_PREEMPT)` 并让出 CPU |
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
| `tick` | `cur->lock` | 只修改 `cur` 的字段 |
| `pick_next` / `steal` | 无 | 获取队列锁；**同一时刻最多持有一把队列锁** |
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
};

struct sched_event {     // trace 事件
  uint64 tick;
  uint16 cpu;
  uint16 type;           // EV_RUN, EV_PREEMPT, EV_SLEEP, EV_WAKE, EV_EXIT, EV_STEAL, EV_DEMOTE, EV_BOOST, EV_PRIO
  int pid;
  int arg;               // 视 type 而定：新优先级/级别/来源 CPU 等
};

int getpinfo(struct pinfo *buf, int n);          // 返回进程数
int getschedstat(struct cpustat *buf, int n);    // 返回 CPU 数
int getschedparams(struct sched_params *out);
int schedtrace(struct sched_event *buf, int n);  // 导出并清空 trace，返回条数；溢出时返回 -1
int schedtrace_ctl(int on);                      // 开关 trace（默认关）
int setpriority(int pid, int prio);
int getpriority(int pid);
```

trace 是内核中固定大小的环形缓冲区（例如 4096 条），用一把单独的自旋锁保护。trace 默认关闭，测试需要时打开，避免影响 usertests 性能。

## 5. 编译配置

```
make qemu SCHED=rr CPUS=1
make qemu SCHED=prio PREEMPT=0          # 非抢占优先级
make qemu SCHED=mlfq TICK_INTERVAL=100000
```

Makefile 将 `SCHED` 转换为 `-DSCHED_POLICY=sched_<name>` 并只链接对应的策略文件。各策略的可调参数集中定义在 `kernel/sched_param.h`，并通过 `getschedparams` 导出，**测试不得写死参数**。

## 6. 未决问题（M1/M2 中决定）

- `tick()` 调用时是否持有 `cur->lock`：持有更安全，但每个 tick 多一次加锁。
- `waitticks` 的统计方式：CPU0 每 tick 扫描全表（O(NPROC)），还是在入队/出队时记录时间戳求差。后者开销小，倾向后者。
- 抢占请求的表示：每 CPU 一个 `need_resched` 标志，还是每进程一个。
- 是否需要 `trylock` 原语（work stealing 中避免长时间自旋）。
