# 期末实验报告草稿：第 1 章、2.1、2.2、2.3.2（任务二：优化进程调度）

本稿按飞书《期末实验报告》模板的章节编号写，定稿后贴回模板。

- **【截图 N】**：要补的终端截图，写明了在哪个配置下运行什么命令，以及截图里应该能看到什么。命令都在本仓库实际运行过，输出与正文数字一致（具体数值每次运行略有不同）。
- **【图 N】**：建议补的示意图或图表，写明了内容和画法。
- 表格可以直接转成 Word 表格。
- 1.1、1.2、2.1 是全组共用的部分，其他任务的内容留了"（待补充）"。

---

## 1 实验目的和要求

### 1.1 实验目的

本次实验是期末综合实验。全组在 xv6-riscv 上集成实现一个操作系统，并分别在进程调度、网络、内存映射、安全四个方向做拓展。目的是：

1. 综合运用课程中的进程管理、内存管理、文件系统、设备与网络、安全机制等原理，理解它们在一个完整内核中如何协作；
2. 能够阅读、修改并扩展一个真实内核的源码，掌握内核开发中的调试、测试与性能分析方法；
3. 针对内核现有机制的不足，提出优化方案，实现并用实验数据评估其效果。

其中任务二（优化进程调度）的具体目的是：

1. 理解 xv6 的进程调度机制：上下文切换、调度循环、时钟中断抢占，以及调度相关的锁；
2. 理解多级反馈队列（MLFQ）的设计思想：在不知道进程运行时长的情况下，兼顾交互进程的响应时间和计算进程的吞吐量；
3. 理解多处理器调度的问题，包括全局就绪队列的锁竞争、负载均衡和缓存亲和性，并在 xv6 上实现每 CPU 多级反馈队列；
4. 设计不依赖具体实现的测试，用测试和对比实验验证调度策略的正确性和效果。

### 1.2 实验要求

| 任务 | 内容 | 完成人 |
|---|---|---|
| 任务一 | 集成实现 OS（待补充） | 全组成员 |
| 任务二 | 优化进程调度：实验十任务 2 方案 A，实现每 CPU 多级反馈队列调度 | 高安程 |
| 任务三 | 网络设计拓展（待补充） | 朱威豪 |
| 任务四 | 内存映射（待补充） | 卢轶 |
| 任务五 | 安全性设计（待补充） | 翁滢嘉 |

任务二（方案 A）的要求：

1. **每 CPU 就绪队列**：每个 CPU 维护一套私有的调度结构，包含 3–4 级队列，配有独立的锁；
2. **队列级联与时间片**：高优先级队列时间片短，低优先级队列时间片长；新进程进入最高级；
3. **降级与防饿死**：用完时间片的进程降级；定期把所有进程提升回最高级；
4. **多核负载均衡**：本地队列全空时，安全地从其他 CPU 偷取高优先级进程；
5. **缓存亲和性**：唤醒睡眠进程时，优先放回它上次运行的 CPU 的队列。

此外，修改后的内核必须仍能通过 xv6 自带的 `usertests`，并要编写测试程序检验上述效果。

---

## 2 实验过程和结果

### 2.1 概述

> 全组版（200 字以内，其他任务的内容待补充）：
>
> 本实验以 MIT xv6-riscv 为基础，全组集成实现了一个可运行的操作系统，并分别在进程调度、网络、内存映射、安全四个方向做了拓展。进程调度方面，在可插拔调度框架上实现了每 CPU 多级反馈队列，支持工作窃取、唤醒亲和性和空闲轮询，通过了 218 项调度测试和 xv6 自带的 usertests。网络方面……（待补充）。内存映射方面……（待补充）。安全方面……（待补充）。

任务二单独的概述（可用于 2.3.2 开头）：

> 任务二先把 xv6 的调度循环改造成"框架 + 策略"的结构。框架负责状态转换、时钟钩子、记账和 trace，策略只决定队列怎么组织、下一个运行谁。在此基础上实现了 RR、优先级、全局 MLFQ 和每 CPU MLFQ 共 4 个策略，其中每 CPU MLFQ 即方案 A 的实现。配套编写了 5 个测试程序共 37 个测试和一键评分脚本。方案 A 在 7 个测试套件（5 种内核配置）中得到 69/69 分，并在单核和 3 核下通过了 `usertests`。对比实验显示，与全局 MLFQ 相比，多核计算负载下的进程迁移从 15 次降到 2 次。

### 2.2 实验环境和工具

| 类别 | 名称与版本 | 用途 |
|---|---|---|
| 操作系统 | Ubuntu 24.04 LTS（x86_64） | 开发与运行环境 |
| 交叉编译器 | `gcc-riscv64-linux-gnu` 13.3.0 | 编译 xv6 内核与用户程序 |
| 模拟器 | QEMU 8.2.2（`qemu-system-riscv64`，`virt` 机器，TCG） | 运行 xv6，多核时用 `CPUS=n` 指定核数 |
| 基础代码 | MIT xv6-riscv（2026 版上游） | 被修改的内核 |
| 脚本 | Python 3 | 评分脚本 `grade-lab-sched`、对比工具 `tools/sched-compare` |
| 调试 | GDB（`make qemu-gdb`）、QEMU monitor（`Ctrl-a c`，`info registers`）、`addr2line`、xv6 的 `Ctrl-p` 进程表 | 定位内核死循环和调度异常 |
| 版本管理与 CI | Git、GitHub Actions | 每次提交自动编译并跑全部测试 |

xv6 的时钟中断间隔为 `TICK_INTERVAL` = 1,000,000 个时钟周期。QEMU `virt` 机器的 `time` CSR 频率是 10 MHz，所以 1 tick ≈ 100 ms。下文的时间单位都是 tick。

---

### 2.3.2 任务二：优化进程调度（完成人：高安程）

#### （1）多级反馈队列与多核调度：技术原理分析

**① xv6 原版的调度机制**

xv6 的每个 CPU 都在 `scheduler()` 里循环。它从 `proc[0]` 开始扫描进程表，遇到第一个 `RUNNABLE` 的进程，就用 `swtch` 切换到它的内核栈。被调度的进程要放弃 CPU 时（时钟中断里调用 `yield()`、`sleep()`、`exit()`），经由 `sched()` 再用 `swtch` 切回调度器。上下文 `struct context` 只保存被调用者保存寄存器（`ra`、`sp`、`s0`–`s11`）：进程的上下文存在 `p->context`，调度器的存在 `cpu->context`。

几个要点：

- **`p->lock` 跨越 `swtch`**：进程在持有 `p->lock` 的情况下修改自己的状态并切换到调度器，由调度器释放；反过来，调度器在持有 `p->lock` 时切换到进程，由进程释放。这保证了进程的状态修改和上下文保存是原子的。另一个 CPU 必须先拿到这把锁，才能运行同一个进程，而那时上下文已经保存好了，所以同一个进程不会同时在两个 CPU 上运行。
- **抢占**：每个 hart 都会收到时钟中断。`usertrap`/`kerneltrap` 收到时钟中断后调用 `yield()`，所以原版是**抢占式**的，时间片固定为 1 tick。
- **原版的不足**：
  1. 没有就绪队列，每次选择都要扫描整个进程表；
  2. 每次都从头扫描，不是严格的轮转；
  3. 时间片固定，进程之间没有优先级，交互进程和计算进程一视同仁；
  4. 多核下所有 CPU 共用一张进程表，同一个进程几乎每次都换 CPU 运行。在 3 核上运行 5 个计算进程，相邻两次运行不在同一 CPU 上的情况接近 50 次（见【截图 8】）。

**② 多级反馈队列（MLFQ）**

调度器通常不知道一个进程还要运行多久，所以无法直接做"短作业优先"。MLFQ 根据进程**过去的行为**推测它的类型：用完时间片的进程可能是计算密集的，把它降到低优先级；很快就主动睡眠的进程可能是交互式的，让它留在高优先级。规则如下（与 OSTEP 第 8 章一致）：

| 规则 | 内容 | 目的 |
|---|---|---|
| 1 | 高层的进程先运行 | 交互进程响应快 |
| 2 | 同层进程轮转 | 同类进程公平 |
| 3 | 新进程进入最高层 | 先假设它是短作业 |
| 4 | 第 k 层的配额为 `MLFQ_SLICE0 << k` 个 tick；在一层**累计**用完配额就降一层，睡眠不重置配额 | 计算进程沉到下层，并用长时间片减少切换；"在配额用完前主动睡眠"的进程无法赖在高层（防刷级） |
| 5 | 每 `MLFQ_BOOST` 个 tick，所有进程回到最高层 | 防止下层进程饿死，并让行为改变了的进程重新分类 |

> 【图 1】MLFQ 示意图：画 4 层队列，标出各层配额 1/2/4/8 tick。用箭头表示"新进程 → level 0"、"用完配额 → 降一层"、"boost → 全部回 level 0"，再画一个 I/O 进程停在 level 0、一个计算进程沉到 level 3。

**③ 多处理器调度**

把单核 MLFQ 直接搬到多核（全局一套队列、一把锁），会遇到两个问题：

1. **锁竞争**：所有 CPU 的每次入队、出队都要抢同一把锁，核数越多竞争越严重；
2. **缓存亲和性**：进程每次从全局队列被任意一个 CPU 取走，经常换 CPU 运行，之前 CPU 缓存中的数据作废。

每 CPU 就绪队列解决了这两个问题，但带来了新问题：**负载不均衡**。一个 CPU 的队列空了，另一个 CPU 的队列里还有进程在等。常见的解决办法是**工作窃取**（work stealing）：空闲 CPU 主动从其他 CPU 的队列里拿走进程。

xv6 还有一个特殊约束：**没有处理器间中断（IPI）**。空闲 CPU 执行 `wfi` 睡下后，只有它自己的下一个时钟中断（最多 1 tick，约 100 ms）才能把它唤醒。如果新进程被放进一个已经睡下的 CPU 的队列，它就要等将近 1 tick，除非别的 CPU 来偷。本实验用**空闲轮询**缓解这个问题：空闲 CPU 先轮询一小段时间再睡。这与 Linux 虚拟机中 haltpoll 的思路相同。

> 【图 2】全局队列与每 CPU 队列对比图。左边画 3 个 CPU 指向同一个全局多级队列（一把锁）；右边画每个 CPU 各有一套多级队列和一把锁，用虚线箭头表示"空闲 CPU 从受害者 CPU 偷取最高层的队尾进程"。

**④ 锁与死锁**

课件建议"先拿全局队列锁、后拿进程锁"。本实验采用相反的顺序：**`p->lock` → 队列锁**，并且**任何时刻最多持有一把队列锁**。原因是 xv6 的 `yield()`、`wakeup()`、`fork()` 在把进程置为 `RUNNABLE` 时本来就持有 `p->lock`，顺着这个现状入队，入队点不需要改造。代价是 `pick_next` 摘下进程后要先放掉队列锁，再拿 `p->lock`。在这个间隙里，进程已经不在任何队列中，别的 CPU 选不到它，所以不会被重复运行。

全局只有一种锁顺序，而且最多同时持有一把队列锁，所以不会出现"两个 CPU 各持有一把队列锁、互相等待"的环路，不会死锁。

---

#### （2）每 CPU 多级反馈队列：设计与实现

**① 总体结构：调度框架 + 策略**

为了让不同的调度算法共用同一套机制和测试，先把 xv6 的调度循环改造成"框架 + 策略"的结构：

- **框架**（`kernel/sched_core.c`，约 540 行）负责机制：`scheduler()` 主循环、所有状态转换点（`fork`、`yield`、`sleep`、`wakeup`、`kill`、`exit`）、时钟钩子、记账（运行时间、等待时间、迁移次数等）、事件 trace，以及给测试用的观测系统调用。
- **策略**（`kernel/sched_<name>.c`）只实现 `struct sched_policy` 中的一组回调，决定"队列怎么组织、下一个运行谁、什么时候让出 CPU"。

编译时用 `make qemu SCHED=<name>` 选择策略。本实验实现了 `orig`（原版行为，作为基线）、`rr`、`prio`、`mlfq`（全局 MLFQ）和 `percpu`（每 CPU MLFQ，即方案 A）5 个策略。

| 回调 | 调用时机 | 调用时持有的锁 |
|---|---|---|
| `enqueue(p, flags)` | `p` 刚变成 `RUNNABLE`；`flags` 区分新建、唤醒、被抢占、主动让出 | `p->lock` |
| `pick_next(cpu)` | 为 `cpu` 选下一个进程并从队列摘下 | 无 |
| `steal(cpu, &victim)` | `pick_next` 返回空时，从别的 CPU 偷取 | 无 |
| `idle(cpu)` | 仍无事可做、即将 `wfi` 之前 | 无（中断关闭） |
| `tick(cur)` | 本 CPU 时钟中断、`cur` 正在运行；返回 1 表示让出 | `cur->lock` |
| `should_preempt(cur, newp)` | `newp` 刚就绪，问是否应抢占正在运行的 `cur` | `newp->lock` |
| `periodic(now)` | CPU0 每 tick 一次（boost） | 无 |

> 【图 3】框架结构图。上层画 5 个策略文件（`orig`/`rr`/`prio`/`mlfq`/`percpu`），中间是 `struct sched_policy` 回调表，下层是 `sched_core.c`。从 xv6 原有代码引出钩子：`fork` → `enqueue(NEW)`，`wakeup`/`kill` → `enqueue(WAKEUP)`，时钟中断 → `tick`，`scheduler()` → `pick_next`/`steal`/`idle`。右侧画观测接口（`getpinfo`、`getschedstat`、`schedtrace`、`getschedparams`）指向用户态测试程序。

调度主循环（`kernel/sched_core.c`）：

```c
for (;;) {
  intr_on(); intr_off();
  stolen = 0;
  p = cur_policy->pick_next(id);            // 先看本地队列
  if (p == 0 && cur_policy->steal) {        // 本地为空：偷取
    p = cur_policy->steal(id, &victim);
    stolen = (p != 0);
  }
  if (p == 0) {
    if (cur_policy->idle && cur_policy->idle(id))
      continue;                             // 轮询时发现有活，再找一遍
    asm volatile("wfi");                    // 睡到下一个中断
    continue;
  }
  acquire(&p->lock);
  if (p->state != RUNNABLE) { release(&p->lock); continue; }  // 防御性复查
  /* 记账、trace（EV_STEAL / EV_RUN） */
  p->state = RUNNING;
  c->proc = p;
  swtch(&c->context, &p->context);
  ...
}
```

**② 每 CPU 队列的数据结构**

```c
struct runqueue {
  struct spinlock lock;                       // 每个 CPU 自己的锁
  struct proc *head[NLEVEL], *tail[NLEVEL];   // 每层一个 FIFO（双向链表）
  uint32 nonempty;                            // 第 k 位 = 第 k 层非空
  int nr;                                     // 排队进程数
} __attribute__((aligned(64)));               // 不同 CPU 的队列不共享 cache line

static struct runqueue rqs[NCPU];
```

- 进程通过 `p->se.rq_next/rq_prev` 链入所在层，`p->se.level` 是层级，`p->se.slice_left` 是本层剩余配额，`p->se.cpu_hint` 记录它所在的队列。
- `nonempty` 位图让"找最高非空层"只需几次位运算。
- `nr` 和 `nonempty` 只在持有本队列锁时写，但允许其他 CPU 无锁读（原子读）。读到旧值只会让一次决定推迟一个 tick，不影响正确性。偷取和轮询正是靠无锁读来避免到处抢锁。

**③ 单 CPU 内的 MLFQ 规则**

时钟中断时，框架调用 `tick`（`kernel/sched_percpu.c`）：

```c
static int percpu_tick(struct proc *cur) {
  catch_up_boost(cur, boost_gen);                       // 规则 5：赶上错过的 boost
  int best = best_level(load_nonempty(&rqs[cpuid()]));
  int resched = best < cur->se.level;                   // 规则 1：本 CPU 有更高层在等
  if (--cur->se.slice_left <= 0) {                      // 规则 4：配额用完
    if (cur->se.level < NLEVEL - 1) {
      cur->se.level++;                                  // 降一层
      sched_trace(EV_DEMOTE, cur, cur->se.level);
      resched = 1;
    } else if (best <= cur->se.level) {
      resched = 1;                                      // 最底层：有同层或更高层在等才轮转
    }
    cur->se.slice_left = slice(cur->se.level);
  }
  return resched;
}
```

- **配额跨睡眠累计**：`enqueue` 不重置 `slice_left`，只在换层时重新填满，所以"在配额用完前 1 tick 主动睡眠"的进程照样会沉下去（防刷级）。
- **boost 用"代数"实现**：框架不允许持有队列锁时去拿 `p->lock`，所以 boost 无法直接修改正在运行或睡眠的进程。CPU0 每 `MLFQ_BOOST` tick 把全局 `boost_gen` 加 1，然后依次锁住每个 CPU 的队列，把排队进程移回 level 0。正在运行或睡眠的进程在下一次 `tick` 或入队时（此时持有 `p->lock`），发现自己记录的代数落后，再回到 level 0。

**④ 多核部分**

| 事件 | 放进哪个 CPU 的队列 | 依据 |
|---|---|---|
| `fork` 新进程 | 负载最轻的 CPU（排队数 + 正在运行的 1 个；平局时优先本 CPU） | 一开始就分散负载 |
| 唤醒 | 上次运行的 CPU（`p->acct.last_cpu`） | 缓存亲和性（要求 5） |
| 被抢占、主动让出 | 当前 CPU | 不迁移 |

- **本 CPU 抢占**：`should_preempt` 只在新就绪的进程进入的正是 `cur` 所在 CPU 的队列、且层级更高时返回 1。全局 MLFQ 会让任意 CPU 让位，而每 CPU 队列中的进程只会在自己的 CPU 上运行，抢占别的 CPU 没有意义。
- **工作窃取**（要求 4）：

  ```c
  // 1. 不加锁选受害者：最高非空层最高的 CPU，同层选排队最多的
  for (i = 0; i < ncpu(); i++) { ... load_nr(&rqs[i]) ... best_level(load_nonempty(&rqs[i])) ... }
  // 2. 只拿受害者一把锁，复查后摘下它最高非空层的队尾进程
  rq_lock(&rqs[v].lock);
  k = best_level(rqs[v].nonempty);
  if (k < NLEVEL) { p = rqs[v].tail[k]; q_remove(&rqs[v], p); ... *victim = v; }
  rq_unlock(&rqs[v].lock);
  ```

  - 偷**最高层**：偷到的是高优先级进程，符合"偷取高优先级进程"的要求；
  - 偷**队尾**：它在那一层中最晚排队，离在受害者上运行最远，偷走对受害者影响最小；
  - **空闲 CPU 上唯一的排队进程也偷**：那个 CPU 可能正睡在 `wfi` 里，要等下一个 tick 才会运行它，而小偷现在就能运行它（这条规则是排查 bug 后加的，见（4）问题 1）。
- **空闲轮询**（`idle` 回调）：空闲 CPU 在 `wfi` 之前，用 `PCPU_POLL` 个时钟周期（默认 0.1 tick）无锁地查看各队列的 `nr`，发现有排队进程就回到调度循环，超时才睡下。

**⑤ 加锁设计汇总**

| 操作 | 持有的锁 | 说明 |
|---|---|---|
| `enqueue`/`dequeue` | `p->lock` → 目标队列锁 | 只拿一把队列锁 |
| `pick_next` | 本 CPU 队列锁 | 先无锁看 `nr`，为 0 直接返回，避免空闲 CPU 反复抢锁 |
| `steal` | 受害者队列锁 | 先无锁选择，再只拿一把锁复查 |
| boost | 逐个拿每个 CPU 的队列锁 | 不同时持有两把 |
| `tick` | `cur->lock` | 只无锁读本 CPU 的 `nonempty` |
| `idle` | 无 | 只做无锁读 |

**⑥ 可调参数**

| 参数 | 默认值 | 含义 |
|---|---|---|
| `MLFQ_LEVELS` | 4 | 每个 CPU 的层数（要求 3–4） |
| `MLFQ_SLICE0` | 1 | level 0 的配额，第 k 层为 `MLFQ_SLICE0 << k`（1/2/4/8 tick） |
| `MLFQ_BOOST` | 50 | boost 周期（tick），0 表示不 boost |
| `PCPU_STEAL` | 1 | 0 = 关闭偷取（对照实验） |
| `PCPU_AFFINITY` | 1 | 0 = 唤醒时放到负载最轻的 CPU（对照实验） |
| `PCPU_POLL` | `TICK_INTERVAL/10` | 空闲轮询的时钟周期数，0 = 不轮询（对照实验） |

所有参数通过 `getschedparams` 系统调用导出，测试据此计算预期值，不写死参数。

**⑦ 可复现的实验步骤**

```bash
# 1. 安装工具链（Ubuntu 24.04）
sudo apt-get install -y git build-essential gcc-riscv64-linux-gnu qemu-system-misc python3

# 2. 获取代码
git clone https://github.com/hanami-ume/os-final-project.git
cd os-final-project

# 3. 以每 CPU MLFQ 启动 xv6（3 个 CPU），Ctrl-a x 退出
make qemu SCHED=percpu CPUS=3
```

在 xv6 中：

```
$ schedinfo          # 查看当前策略和参数（截图 1）
$ smptest            # 多核测试（截图 3）
$ schedviz cpu       # 运行 CPU 密集负载，打印各 CPU 时间线和进程表（截图 8）
```

单核规则和对照实验：

```bash
make qemu SCHED=percpu CPUS=1                 # 在 xv6 中运行 mlfqtest（截图 2）、schedviz mixed（截图 9）
make qemu SCHED=percpu CPUS=3 PCPU_STEAL=0    # 在 xv6 中运行 smptest smp_steal（截图 5）
make qemu SCHED=percpu CPUS=3 PCPU_AFFINITY=0 # 在 xv6 中运行 smptest smp_affinity（截图 6）
make qemu SCHED=percpu CPUS=3 PCPU_POLL=0     # 在 xv6 中运行 schedviz -s mixed（截图 7）
```

自动评分与对比实验（在宿主机上）：

```bash
./grade-lab-sched -p percpu               # 方案 A 的全部测试（截图 4）
./grade-lab-sched -p percpu --usertests   # 另外跑 xv6 自带的 usertests
tools/sched-compare -n 5                  # 5 个策略 × 1/3 核 × 4 种负载的对比表（约 5 分钟）
tools/sched-compare -p percpu -c 3 -n 5 -m PCPU_STEAL=0   # 关闭偷取的对照
```

---

#### （3）调度测试及结果

**① 测试设计原则**

调度测试最容易写成"看 printf 是否交替出现"，这种测试在 QEMU 上很不稳定，而且只能看出"有没有轮转"。本实验的测试遵循以下原则：

1. **只通过观测接口看系统**：
   - `getpinfo`：每个进程的状态、层级、运行/等待 tick、迁移次数；
   - `getschedstat`：每个 CPU 的选择次数、偷取次数、队列锁自旋次数；
   - `schedtrace`：内核记录的调度事件，包括 RUN、PREEMPT、SLEEP、WAKE、STEAL、DEMOTE、BOOST 等。

   测试不读策略的数据结构，所以同一套测试可以评判任何写法的实现。
2. **以内核 tick 和 trace 为准**，不用墙上时间。trace 中每个事件都带 `time` CSR 时间戳（10 MHz），可以精确到微秒。
3. **按 trace 回放判定**：测试按事件顺序重放 trace，跟踪每个进程的状态、层级和所在队列，再检查调度规则。例如"每次偷取都拿了受害者最高层的进程"。
4. **不写死参数**：层数、配额、boost 周期都从 `getschedparams` 读出再计算预期；评分时还会用非默认参数（3 层、配额 2/4/8、boost 40）再跑一遍。
5. **考虑 xv6 没有 IPI**：多核判据都允许 1 tick 的延迟。

**② 测试用例**

方案 A 的评分共 7 个测试套件（5 种内核配置）、69 分：

| 套件 | 配置 | 内容 | 分数 |
|---|---|---|---|
| `percpu-l1-cpu1` / `-cpu3` | 1 核 / 3 核 | 9 个与策略无关的不变量：记账正确、没有丢失进程、kill 正常、同一进程不会同时在两个 CPU 上运行等 | 9 + 9 |
| `percpu-l2-cpu1` | 1 核 | `mlfqtest` 全部 6 个：单核时必须与 MLFQ 行为一致 | 6 |
| `percpu-l3-cpu3` | 3 核 | `smptest` 全部 10 个（每个 2 分） | 20 |
| `percpu-l3-cpu2` | 2 核 | 同上 | 10 |
| `percpu-l3-cpu3-l3` | 3 核，3 层，配额 2/4/8，boost 40 | 同上 | 10 |
| `percpu-l3-cpu3-nosteal` | 3 核，关闭偷取和亲和性 | 偷取和亲和性测试不适用，其余必须仍然通过 | 5 |

MLFQ 规则的测试（`mlfqtest`，单核）：

| 测试 | 判据 | 对应要求 |
|---|---|---|
| `mlfq_new_top` | 新进程从 level 0 开始，从创建到运行 < 0.5 tick | ② |
| `mlfq_demote` | CPU 密集进程依次降到 1, 2, …, 最底层，相邻两次降级恰好相隔该层配额 | ②③ |
| `mlfq_bottom_rr` | 最底层的进程每次运行恰好一个底层配额，轮流运行 | ② |
| `mlfq_io_stay` | 计算进程都在下层时，I/O 进程每次被唤醒都在 0.5 tick 内运行；I/O 进程从不沉到最底层 | 规则 1 |
| `mlfq_boost` | 相邻两次 boost 恰好相隔 `boost_interval`；boost 后沉底的进程回到 level 0 | ③ |
| `mlfq_gaming` | 每次在配额用完前 1 tick 主动睡眠的进程仍然沉到最底层 | 防刷级 |

多核测试（`smptest`）：

| 测试 | 判据 | 对应要求 |
|---|---|---|
| `smp_balance` | 2×ncpu 个计算进程：总耗时 ≤ 理想值 ×1.3 + 3 tick；每个 CPU 利用率 ≥ 70%；fork 时就分散到各 CPU | ①④ |
| `smp_steal` | 长短不一的进程：每个进程等待期间"有 CPU 空闲"的时间 ≤ 2 tick（工作守恒）；发生了偷取；偷取拿的是最高层 | ④ |
| `smp_steal_prio` | 人为构造受害者队列中高低层混杂的场景，检查每次偷取都拿最高层的进程 | ④ |
| `smp_affinity` | 唤醒后的运行全部在上次运行的 CPU 上，除非中间被偷；迁移次数 ≤ 运行次数的 30% | ⑤ |
| `smp_local_preempt` | 唤醒的 I/O 进程在本 CPU 的下一个 tick 抢占低层的计算进程；其他 CPU 上的进程不被无谓抢占 | ②（多核下的规则 1） |
| `smp_boost` | boost 后每个 CPU 上的进程都回到 level 0 | ③ |
| `smp_forkwait` | 100 轮 fork/exit/wait 在 20 tick 内完成；空闲 CPU 睡下后，新进程也能马上运行 | ④（回归测试） |
| `smp_idle_poll` | 唤醒到刚空闲的 CPU 上的进程，平均等待 ≤ 忙等时长的 1/4 | 空闲轮询（回归测试） |
| `smp_contention` | 记录选择次数、偷取次数、队列锁自旋次数（只记录数据） | ① |
| `smp_stress` | 2×ncpu 个 worker 跑 6 秒：fork/exit、睡眠、管道、kill 混合；无 panic、无死锁、无丢进程 | ① |

**③ 测试结果**

> 【截图 1】`make qemu SCHED=percpu CPUS=3`，在 xv6 中运行 `schedinfo`。应能看到：`policy=percpu ncpu=3`，`mlfq: levels=4 boost_interval=50 slices=1 2 4 8`，`percpu: steal=1 wake_affine=1 idle_poll=100000`，以及每个 CPU 的 `steals`、`rq_spins` 统计。

> 【截图 2】`make qemu SCHED=percpu CPUS=1`，运行 `mlfqtest`。应能看到 6 个 `test mlfq_xxx: OK`。

> 【截图 3】`make qemu SCHED=percpu CPUS=3`，运行 `smptest`。每个测试都会打印测得的数据，例如：
>
> ```
> smp_balance: 6 x 8 ticks on 3 cpus: span 16.2 ticks (ideal 16.0)
> smp_steal: 23 steals; waiting while a cpu was idle: longest 0.0, total 0.2 ticks
> smp_steal_prio: 3 rounds, 25 steals checked, 6 with other levels waiting on the victim, 0 took a lower level
> smp_affinity: 47 of 47 wakeups ran on the same cpu; 0 migrations in 50 runs
> smp_local_preempt: ... 30 woken while a lower-level hog ran on their cpu, 0 of them waited more than 1.25 ticks; 72 hog preemptions, 0 for nothing
> smp_forkwait: 100 fork/exit/wait rounds in 4 ticks
> smp_idle_poll: ... the woken process started after avg 21 us, max 42 us (28 of 30 rounds)
> smptest: ALL 10 TESTS PASSED
> ```

> 【截图 4】宿主机上运行 `./grade-lab-sched -p percpu`。应能看到 7 个 suite 的每个测试都是 `OK`，最后 `Score: 69/69`。

结果汇总：

| 项目 | 结果 |
|---|---|
| 方案 A（`percpu`）评分 | 69/69 |
| 全部 5 个策略评分 | 218/218 |
| `usertests`（xv6 自带回归测试） | 5 个策略在 `CPUS=1` 和 `CPUS=3` 下均为 `ALL TESTS PASSED` |
| CI（GitHub Actions） | 每次提交自动运行上述全部测试，均通过 |

对照实验：关掉某个机制后，对应的测试会失败。这说明测试确实在检验这个机制：

> 【截图 5】`make qemu SCHED=percpu CPUS=3 PCPU_STEAL=0`，运行 `smptest smp_steal`。应看到：
>
> ```
> smp_steal: 0 steals; waiting while a cpu was idle: longest 1.0, total 14.8 ticks
> test smp_steal: FAIL: no process was stolen [user/smptest.c:440]
> ```
>
> FAIL 行后面会自动打印这段时间的各 CPU 时间线：cpu2 在第 20 tick 左右就空了（一串 `.`），而 cpu0 上的进程还在轮流运行到第 35 tick。截图要包含这段时间线。

> 【截图 6】`make qemu SCHED=percpu CPUS=3 PCPU_AFFINITY=0`，运行 `smptest smp_affinity`。应看到：
>
> ```
> smp_affinity: 8 of 46 wakeups ran on the same cpu; 38 migrations in 49 runs
> test smp_affinity: FAIL: 38 woken processes ran on another cpu without being stolen ...
> ```
>
> 与【截图 3】中默认配置的 `47 of 47 wakeups ran on the same cpu; 0 migrations` 对照。

> 【截图 7】空闲轮询的效果。分别在 `make qemu SCHED=percpu CPUS=3` 和 `make qemu SCHED=percpu CPUS=3 PCPU_POLL=0` 下各运行 3 次 `schedviz -s mixed`，对比每行 `SUMMARY` 中的 `span`（总耗时）和 `wait`（平均等待）。实测默认配置 `span=10.0–10.4`、`wait=0.3–0.5`，不轮询时 `span=11.5–13.5`、`wait=0.8–1.9`。

**④ 测试本身的有效性**

测试通过不等于实现正确：测试可能太宽松。为了检验测试，故意制造了 12 个有 bug 的 `percpu` 变体（变异测试），看测试能否把它们抓出来：

| 有 bug 的变体 | 抓到它的测试 |
|---|---|
| 不偷取（但声称有偷取） | `smp_steal`、`smp_forkwait`、`smp_steal_prio` |
| 偷取时选不出受害者 | `smp_steal`、`smp_forkwait`、`smp_steal_prio` |
| 不偷空闲 CPU 上唯一的排队进程（旧规则） | `smp_forkwait` |
| 偷最底层而不是最高层的进程 | `smp_steal_prio`、`smp_steal` |
| fork 总是放在当前 CPU | `smp_balance`、`smp_local_preempt` |
| 唤醒时放到最空闲的 CPU（无亲和性） | `smp_affinity`、`smp_steal_prio` |
| 跨 CPU 抢占 | `smp_local_preempt` |
| 不按层级抢占 | `smp_local_preempt`（不是每次都能抓到） |
| boost 只处理 CPU0 的队列 | `smp_boost` |
| 不做 boost（但声称有） | `smp_boost` |
| 空闲 CPU 不轮询（但声称轮询） | `smp_idle_poll` |
| `tick` 看错 CPU 的队列 | `smp_local_preempt`（7 次中抓到 4 次） |

12 个变体中有 11 个被稳定抓到。剩下的"`tick` 看错队列"几乎等价于正确实现：唤醒时框架已经对所有 CPU 检查过抢占，`tick` 里的检查只是后备。此外，单核 MLFQ 的 10 个变体（可刷级、新进程放在底层、不降级、boost 死循环等）全部被 `mlfqtest` 抓到。

变异测试只能说明测试能抓到错误，不能说明写法不同的正确实现也能通过。为此又用与参考实现不同的数据结构重写了一遍 4 个策略。例如每 CPU 一条链表、偷"排队最多的 CPU 的最高层第一个"。这一遍发现了测试和讲义各一处问题，见（4）问题 6。

**⑤ 对比实验**

用 `tools/sched-compare` 在同样的负载下比较 5 个策略，每组运行 5 次取平均。负载：`cpu` 为 CPU 数 + 2 个计算进程；`io` 为同样个数的进程，循环"少量计算 + 睡 1 tick"；`mixed` 为 2 个计算 + 2 个 I/O；`forkburst` 为一次 fork 12 个各 1 tick 的短进程。

单核（`CPUS=1`，单核时 `percpu` 与 `mlfq` 数据相同）：

| 负载 | 策略 | 总耗时 | CPU 利用率 | 平均响应 | 平均等待 | 切换次数 |
|---|---|---|---|---|---|---|
| mixed | orig | 20.8 | 95% | 0.8 | 10.1 | 46 |
| | rr | 25.8 | 76% | 1.8 | 12.6 | 37 |
| | mlfq | **19.8** | **99%** | 0.8 | **4.8** | 42 |
| forkburst | orig | 11.6 | 99% | 5.1 | 10.6 | 25 |
| | rr | 11.6 | 99% | 5.1 | **5.1** | 13 |
| | mlfq | 11.8 | 99% | 5.1 | 10.7 | 36 |

多核（`CPUS=3`，`cpu` 负载：5 个计算进程，各 10 tick）：

| 策略 | 总耗时 | 利用率 | 平均等待 | 切换 | 迁移 | 偷取 | 锁自旋 |
|---|---|---|---|---|---|---|---|
| orig | 17.7 | 93% | 6.3 | 58 | 42 | 0 | 0 |
| rr | 17.6 | 94% | 6.9 | 32 | 23 | 0 | 43 |
| mlfq（全局队列） | 17.9 | 92% | 6.0 | 29 | 15 | 0 | 811 |
| **percpu** | **17.3** | **95%** | **4.7** | **27** | **2** | 3 | 123 |

`percpu` 的三个机制（`CPUS=3`，分别关掉一个）：

| 负载 | 配置 | 总耗时 | 利用率 | 平均等待 | 迁移 | 锁自旋 |
|---|---|---|---|---|---|---|
| cpu | 默认 | 17.3 | 95% | 4.7 | 2 | 123 |
| | 关闭偷取 | 20.5 | 80% | 7.6 | 0 | 0 |
| io | 默认 | 9.5 | — | 0.0 | 13 | 1701 |
| | 关闭亲和性 | 9.5 | — | 0.0 | 26 | 1648 |
| | 关闭轮询 | 9.6 | — | 0.1 | 16 | 247 |
| mixed | 默认 | 10.5 | 62% | 0.3 | 3 | 557 |
| | 关闭轮询 | 12.8 | 51% | 1.6 | 5 | 9 |

> 【截图 8】分别在 `make qemu SCHED=orig CPUS=3` 和 `make qemu SCHED=percpu CPUS=3` 下运行 `schedviz cpu`，左右并排截图。时间线上，`orig` 的每个 CPU 每个 tick 都换进程（字母不断变化），进程表的 `migr` 列每个进程约 10 次；`percpu` 的每个 CPU 长时间运行同一个进程，`migr` 列为 0 或 1，CPU 表中可以看到少量 `steals`。

> 【截图 9】单核下 MLFQ 与 RR 的对比。分别在 `make qemu SCHED=rr CPUS=1` 和 `make qemu SCHED=percpu CPUS=1` 下运行 `schedviz mixed`，上下并排截图。RR 的时间线是 `AACCAACC…`，最后一段 `......` 是两个计算进程跑完后只剩 I/O 进程、CPU 空转；进程表中 I/O 进程（`io` 行）的 `wait` 约 15 tick。percpu 的时间线没有空转，I/O 进程的 `wait` 只有 0.4–1.4 tick，总时长从约 25 tick 缩短到约 19 tick。

> 【图 4】柱状图：`CPUS=3`、`cpu` 负载下 4 个策略的"迁移次数"（42/23/15/2），并在旁边画"平均等待"（6.3/6.9/6.0/4.7）。

> 【图 5】柱状图：`percpu` 关掉偷取、亲和性、轮询后的变化。三组柱分别是 `cpu` 负载的总耗时（17.3 → 20.5）、`io` 负载的迁移次数（13 → 26）、`mixed` 负载的总耗时（10.5 → 12.8），每组两根柱（默认 / 关闭）。

结论：

1. **MLFQ 兼顾交互进程**：单核 `mixed` 负载下，I/O 进程醒来就能抢占沉到下层的计算进程。与 RR 相比，平均等待从 12.6 降到 4.8 tick，总耗时从 25.8 降到 19.8 tick。代价是短作业：level 0 只有 1 tick 配额，略长于配额的短作业会被拆开，`forkburst` 的平均等待是 RR 的两倍。
2. **每 CPU 队列保持了亲和性**：多核 `cpu` 负载下，迁移次数从全局 MLFQ 的 15 次降到 2 次，平均等待也最低。
3. **偷取保证了负载均衡**：5 个进程分到 3 个 CPU 上必然是 2/2/1。不偷取时，那个 CPU 跑完唯一的进程后就空闲，利用率从 95% 降到 80%，总耗时增加 18%。
4. **空闲轮询弥补了没有 IPI 的问题**：关掉轮询后，`mixed` 负载总耗时增加 22%。
5. **锁竞争是双面的**：大家都忙时（`cpu` 负载），每 CPU 队列的锁自旋（123）远低于全局队列（811）；但大家都闲时（`io` 负载），几个正在轮询的空闲 CPU 会同时去偷同一个刚被唤醒的进程，自旋反而更多（关掉轮询后从 1701 降到 247）。这是可以继续优化的地方。

说明：xv6 运行在 QEMU 中，迁移没有真实的缓存代价，所以亲和性的收益在这里只体现为迁移次数，体现不到运行时间上；锁自旋次数受宿主机线程交错影响，噪声很大，只能看数量级。

---

#### （4）调度异常结果与排查分析

**问题 1：`usertests` 在 3 核下超时**

- **现象**：`smptest` 全部通过，但 `usertests` 在 `CPUS=3` 下 10 分钟都跑不完，卡在 `twochildren`（1000 轮"fork 两个子进程再等待"）。
- **排查**：
  1. 用 `Ctrl-p` 打印进程表：有一个 `RUNNABLE` 进程排在某个 CPU 的队列里，三个 CPU 却都在 `scheduler` 里。用 QEMU monitor 的 `info registers` 看 PC，三个 CPU 都停在 `wfi` 上。
  2. 临时加了队列一致性检查，排除了链表损坏。
  3. 隔几秒再按一次 `Ctrl-p`，发现进度在走，只是很慢。说明不是死锁，而是每一轮都在等。
- **原因**：第一版偷取规则不偷"空闲 CPU 上唯一的排队进程"，理由是"它马上就会自己运行"。但 xv6 没有 IPI，那个空闲 CPU 正睡在 `wfi` 里，要等它自己的下一个时钟中断（约 100 ms）。而 fork 恰好把子进程放在负载最轻的 CPU，也就是这个空闲 CPU。于是每一轮 fork 都要白等一两个 tick。
- **解决**：任何排队进程都可以被偷。修改后 `twochildren` 8 秒通过。为此新增了回归测试 `smp_forkwait`：100 轮 fork/exit/wait 必须在 20 tick 内完成（修复前 103 tick，修复后约 4–6 tick）。

**问题 2：`usertests` 的 `reparent2` 在 3 核下偶发 "fork failed"**

- **现象**：修好问题 1 之后才暴露出来，约 2/7 的概率失败。`reparent2` 循环 800 次制造孤儿进程，交给 init 回收。
- **排查**：
  1. 在 `allocproc` 失败时临时打印进程表：64 项中约 55 个是 `ZOMBIE`，都在等 init 回收；init 自己是 `RUNNABLE`，已经降到 level 1–3。回收大进程映像本身需要不少 CPU，init 因此被降级。
  2. 对照实验：全局队列的 `mlfq` 4/4 通过，`percpu` 约 2/7 失败；让 init 永不降级后，`percpu` 6/6 通过。说明问题出在"降了级的 init 等不到 CPU"。
  3. 抓 trace：CPU0 几乎整段时间都空闲、睡在 `wfi` 里，而 init 每次被唤醒都排在一个忙碌 CPU 的队列里，要等约 1 ms，直到那个 CPU 跑完手上的进程、进入调度循环时把它偷走。全局队列下，任何一个刚空出来的 CPU 都能马上取到 init。
- **试过但无效**：改偷队头（无改善）；唤醒时若上次的 CPU 空闲就放到唤醒者的 CPU（4/5）；上次的 CPU 有更高层进程时改放最空闲的 CPU（1/6，更糟）。
- **解决**：增加空闲轮询，让刚空闲的 CPU 先轮询 0.1 tick 再睡。之后 `reparent2` 单独跑 6/6、完整 `usertests` 连续通过。为此新增了回归测试 `smp_idle_poll`：有轮询时被唤醒的进程平均约 20 µs 就开始运行，没有轮询时要 3.5–5.5 ms。

> 【图 6】问题 2 的时间线示意（可以用 `schedviz` 的时间线截图代替）。画 3 个 CPU 的时间轴：CPU0 一直空闲（`.`）；CPU1、CPU2 在运行 usertests 的子进程；init 被唤醒后排在 CPU1 的队列里，直到 CPU1 进入调度循环才被偷走运行。对比加了轮询之后：CPU0 在空闲后的 0.1 tick 内就把 init 接走。

**问题 3：MLFQ 的 boost 让整个内核挂死**（全局 MLFQ 阶段发现，`percpu` 沿用了修复）

- **现象**：某个有 bug 的变体（所有进程都不降级）运行时，整个系统没有任何响应，连 `Ctrl-p` 都没反应。
- **排查**：用 QEMU monitor（`Ctrl-a c`，`info registers`）取出各 CPU 的 PC，再用 `riscv64-linux-gnu-addr2line -e kernel/kernel <PC>` 定位到 boost 函数中的循环。
- **原因**：第一版 boost 把每一层（包括 level 0）的进程摘下，再追加到 level 0 队尾。遍历 level 0 时，只要有两个以上的进程就会无限循环：A 被追加到 B 之后，B 的 `next` 又指向 A。这段代码在时钟中断里运行，持有队列锁、关着中断，所以整个内核挂死。正确的策略只有在 boost 的那一刻 level 0 有 ≥ 2 个排队进程时才会触发，第一版的 6 个测试都没覆盖到。
- **解决**：level 0 的进程原地更新，只移动其他层。在 `mlfq_boost` 测试中加入 3 个每 tick 都醒来的 I/O 进程，保证 boost 时 level 0 有多个排队进程；旧代码作为变体保留，新测试能稳定抓到它。

**问题 4：trace 记录顺序导致测试误报**

- **现象**：`smp_steal_prio` 偶发报告"偷取拿了低层进程"，而且在几个与偷取无关的变体上也出现过。
- **原因**：唤醒事件 EV_WAKE 在进程**入队之前**记录，偷取事件 EV_STEAL 在**偷到之后**记录。如果唤醒者正在等受害者的队列锁，小偷先拿到锁、偷走了一个低层进程，那么 trace 里那个高层进程看起来"已经在受害者队列里了"，实际上它还没入队。宿主机挂起持锁的 vCPU 线程时，这个窗口可以长达几毫秒。
- **解决**：回放时不计偷取前 50 µs 内才变为 `RUNNABLE` 的进程；判据从"每次都必须取最高层"改为"取错的次数 ×4 ≤ 混杂偷取次数"。"偷最底层"的变体在每次混杂偷取时都会取错（实测 9/9），仍然能被抓到。同一类问题还有 boost 和降级的顺序：原来先让新的 boost 代数可见、后记录 EV_BOOST，另一个 CPU 上的进程可能在这之间降级，于是它的 DEMOTE 出现在 BOOST 之前，`smp_boost` 偶发误报。修改为先记录 EV_BOOST，再让新的代数可见。

**问题 5：`smp_idle_poll` 结果呈双峰，偶发失败**

- **现象**：完整评分中偶发一次失败（平均 1572 µs，阈值 1250 µs）。重复运行发现，通常约 20 µs，但约 1/15 的运行中有几轮等满 5 ms。
- **原因**：测试的前提"子进程被唤醒到一个空闲 CPU 上"不总成立。宿主机的调度抖动可能让子进程跑到测试进程所在的 CPU 上，此后唤醒亲和性每次都把它送回这个忙碌的 CPU，而其他 CPU 已经空闲超过轮询窗口、睡下了。
- **解决**：每轮用 `getpinfo` 检查前提，只评判前提成立的轮次，凑够 28 轮为止（最多 100 轮）。修改后 35 次运行全部通过（其中 15 次宿主机加压），不轮询的变体仍然被抓到。

**问题 6：测试本身会放过 bug，或对正确实现过严**

- **测试太松**（变异测试发现）：
  - 亲和性：`pause()` 的睡眠者每个 tick 都被 CPU0 按进程表顺序一起唤醒，"唤醒放到最空闲的 CPU"的错误实现恰好每次都把同一个进程放回同一个 CPU。改为由测试进程逐个写管道唤醒，并要求"唤醒后在别的 CPU 运行，必须有对应的 EV_STEAL"。
  - 偷取顺序：自然负载下偷取会在 1 tick 内消除不平衡，受害者队列里很少同时有高低层进程，"偷最底层"的错误实现查不出来。于是新增 `smp_steal_prio`，人为制造这种场景。
- **测试太严**（第二套实现发现）：
  - `mlfq_io_stay`：I/O 进程被唤醒后、运行之前恰好发生 boost，计算进程回到 level 0 并排在它前面。MLFQ 的规则并没有规定 boost 后的排队顺序，所以改为不评判这种唤醒。
  - 讲义漏写了一条规则：最底层配额用完时，第二套实现总是让出 CPU，即使没有别的进程在等，于是被 `smp_local_preempt` 判为"无谓的抢占"。这在 trace 上与测试要抓的跨 CPU 抢占无法区分，所以测试不放宽，而是在讲义中写明"有同层或更高层在等才让出"。

**局限与可改进之处**

1. **没有 IPI**：唤醒落在忙碌 CPU 上时，抢占要等那个 CPU 的下一个 tick；落在已经睡下的 CPU 上时，只能靠别的 CPU 偷取。空闲轮询只覆盖刚空闲的 CPU，代价是每次空闲最多空转 0.1 tick。
2. **偷取时的锁竞争**：多个轮询中的 CPU 会同时去偷同一个进程。可以像 Linux 的 nohz 空闲均衡那样，指定一个 CPU 代替所有空闲 CPU 做均衡。
3. **按 tick 记账**：总在 tick 到来之前就睡下的进程不会被记账，可以利用这一点留在高层。更精确的做法是在 RUN 和停止时读 `time` CSR 按微秒记账。
4. **只在本地队列全空时偷取**，不做周期性的主动均衡。

---

## 参考文献（建议）

[1] Russ Cox, Frans Kaashoek, Robert Morris. xv6: a simple, Unix-like teaching operating system (RISC-V version)[M/OL]. MIT PDOS. https://pdos.csail.mit.edu/6.1810/
[2] Remzi H. Arpaci-Dusseau, Andrea C. Arpaci-Dusseau. Operating Systems: Three Easy Pieces[M/OL]. Arpaci-Dusseau Books: 第 8 章 Scheduling: The Multi-Level Feedback Queue; 第 10 章 Multiprocessor Scheduling.
[3] Robert D. Blumofe, Charles E. Leiserson. Scheduling multithreaded computations by work stealing[J]. Journal of the ACM, 1999, 46(5): 720-748.
[4] The Linux Kernel Documentation. CFS Scheduler; Scheduler Domains; Guest halt polling[EB/OL]. https://docs.kernel.org/
[5] 武汉大学国家网络安全学院. 《操作系统设计与实践》实验八：进程调度；实验十：期末综合实验[Z]. 2026.
