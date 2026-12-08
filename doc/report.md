# 操作系统期末实验报告：在 xv6-riscv 上集成实现操作系统并优化进程调度

武汉大学国家网络安全学院　高安程、朱威豪、卢轶、翁滢嘉（学号见封面）

> 本文按《期末实验报告》模板的章节编号撰写（1 实验目的和要求，2.1 概述，2.2 环境，2.3.1 任务一，2.3.2 任务二），定稿时贴回 Word 模板。文中【截图 x-y】是需要补的终端截图，每处都写明了运行配置、命令和截图中应能看到的内容；具体的拉取、编译、演示步骤见 [`doc/integrate/demo.md`](integrate/demo.md)。图 1–6 在 `doc/figures/`，由 `doc/figures/make_figures.py` 生成。定稿时删除本段。

---

## 1 实验目的和要求

### 1.1 实验目的

本次实验是期末综合实验。我们在 xv6-riscv 上把前九次实验的成果集成为一个完整的操作系统，再分别在进程调度、网络、内存映射、安全四个方向做拓展。实验目的有三点：

1. 综合运用进程管理、内存管理、文件系统、设备与网络、安全机制等原理，理解这些机制在同一个内核中如何相互影响；
2. 阅读、修改并扩展真实内核的源码，掌握内核开发中的移植、调试、测试与性能分析方法；
3. 针对内核现有机制的不足提出优化方案，实现它，并用实验数据评估效果。

任务一（集成）关注第 1、2 点：各次实验的代码基于不同版本的 xv6，单独测试都能通过，合在一起后，写时复制、每 CPU 分配器、超级页、读写锁、大文件和软链接会在缺页处理、物理页释放、锁和路径解析上发生交叉，集成的价值在于把这些交叉点找出来并处理正确。任务二（优化进程调度）关注第 3 点：理解 xv6 的调度机制、多级反馈队列（MLFQ）和多处理器调度中的锁竞争、负载均衡与缓存亲和性问题，在 xv6 上实现每 CPU 多级反馈队列，并设计与实现无关的测试来检验它。

### 1.2 实验要求

| 任务 | 内容 | 完成人 |
|---|---|---|
| 任务一 | 集成实现 OS：统一目录结构与 Makefile，集成 syscall、traps、pgtbl、cow、lock、fs 各次实验的功能并通过各自的测试 | 全组成员 |
| 任务二 | 优化进程调度：实验十任务 2 方案 A，实现每 CPU 多级反馈队列调度 | 高安程 |
| 任务三 | 网络设计拓展（待补充） | 朱威豪 |
| 任务四 | 内存映射（待补充） | 卢轶 |
| 任务五 | 安全性设计（待补充） | 翁滢嘉 |

任务一的要求来自课件"任务 1：集成前面的各次任务，形成一个完整的 OS"：

1. **工程规范**：统一目录结构，Makefile 完整，测试程序全部加入 `UPROGS`，核心数据结构与关键逻辑有注释；
2. **系统调用**：trace、sysinfo、sandbox（含路径白名单拦截）；
3. **trap 与调试**：backtrace 并挂载到 `panic`，alarm（`sigalarm`/`sigreturn`）；
4. **页表**：vmprint、pgaccess、ugetpid（共享页加速）、superpages；
5. **内存**：写时复制 fork（COW），每 CPU 空闲链表的物理内存分配器及跨 CPU 偷取；
6. **锁**：读写自旋锁（RWSpinlock），应用于 `itable.lock`，并防止写者饿死；
7. **文件系统**：双级间接块（大文件），符号链接（symlink）及死循环深度检测；
8. **测试**：`usertests`、`kalloctest`、`cowtest`、`pgtbltest`、`symlinktest`、`bigfile` 等全部通过。

任务二（方案 A）的要求：

1. **每 CPU 就绪队列**：每个 CPU 维护一套私有的调度结构，包含 3–4 级队列，配有独立的锁；
2. **队列级联与时间片**：高优先级队列时间片短，低优先级队列时间片长，新进程进入最高级；
3. **降级与防饿死**：用完时间片的进程降级，定期把所有进程提升回最高级；
4. **多核负载均衡**：本地队列全空时，安全地从其他 CPU 偷取高优先级进程；
5. **缓存亲和性**：唤醒睡眠进程时，优先放回它上次运行的 CPU 的队列。

两个任务共同的约束是修改后的内核仍要通过 xv6 自带的 `usertests`。

---

## 2 实验过程和结果

### 2.1 概述

本实验以 MIT xv6-riscv 为基础。任务一把前九次实验的 14 项功能移植到同一个内核中，新增系统调用 13 个（30–42 号），为每项功能保留原实验的测试程序，并编写一键测试脚本 `grade-lab-integrate`（7 种内核配置、33 项测试）。集成中我们排查并解决了 7 个问题，其中最典型的是写时复制与内存耗尽、锁统计表与 pipe 释放之间的交互，它们在各次实验单独测试时都没有暴露。任务二把 xv6 的调度循环改造成"框架 + 策略"的结构，实现了每 CPU MLFQ，支持工作窃取、唤醒亲和性和空闲轮询。全部 5 个调度策略通过 218 项调度测试；与全局 MLFQ 相比，3 核计算负载下的进程迁移从 15 次降到 2 次。网络、内存映射、安全三个方向（待补充）。

### 2.2 实验环境和工具

| 类别 | 名称与版本 | 用途 |
|---|---|---|
| 操作系统 | Ubuntu 24.04 LTS（x86_64，WSL2） | 开发与运行环境 |
| 交叉编译器 | `gcc-riscv64-linux-gnu` 13.3.0 | 编译 xv6 内核与用户程序（`-Werror`） |
| 模拟器 | QEMU 8.2.2（`qemu-system-riscv64`，`virt` 机器，TCG） | 运行 xv6，`CPUS=n` 指定核数 |
| 基础代码 | MIT xv6-riscv 上游 `fa2ddcb7`（2026-11-05） | 被修改的内核 |
| 代码格式 | clang-format 20（`make fmt`） | 统一代码风格，CI 检查 |
| 脚本 | Python 3 | 评分脚本 `grade-lab-sched`、`grade-lab-integrate`，对比工具 `tools/sched-compare` |
| 调试 | GDB（`make qemu-gdb`）、QEMU monitor（`Ctrl-a c`，`info registers`）、`riscv64-linux-gnu-addr2line`、xv6 的 `Ctrl-p` 进程表、内核 backtrace | 定位内核死循环、panic 和调度异常 |
| 版本管理与 CI | Git、GitHub Actions（Ubuntu、macOS） | 每次提交自动编译、检查格式并运行测试 |

xv6 的时钟中断间隔为 `TICK_INTERVAL` = 1,000,000 个时钟周期，QEMU `virt` 机器的 `time` CSR 频率是 10 MHz，所以 1 tick 约 100 ms。下文的时间单位都是 tick。

---

### 2.3.1 任务一：集成实现完整的操作系统（完成人：全组成员）

#### （1）集成的技术原理分析

**① 集成问题的性质**

我们手上的九次实验代码分别基于 MIT 6.1810 2026 年 lab 仓库的不同分支，而本仓库基于更新的上游 xv6（`fa2ddcb7`），并且已经包含任务二的调度框架。上游在这期间改了不少名字：`printf()` 变成 `printk()`，`fork()/exit()/wait()` 变成 `kfork()/kexit()/kwait()`，`sleep` 系统调用变成 `pause`。lab 代码与本仓库没有共同的 git 历史，所以我们没有用 `git merge` 或整文件覆盖，而是逐项取出每个 lab 相对于它自己基线的 diff，读懂之后在本仓库对应位置手工落地，称为**移植**。移植的难点集中在三类位置：调度框架已经改过的钩子点（时钟中断、进程置为就绪），多项功能共同修改的函数（缺页处理、物理页释放、`walk`），以及多项功能共享的编号空间（系统调用号、PTE 保留位）。

**② 系统调用的分发与拦截**

用户程序执行 `ecall` 后，`usertrap()` 调用 `syscall()`，后者从陷阱帧的 `a7` 取系统调用号、查表调用内核函数，把返回值写回 `a0`。trace 和 sandbox 都利用这一个汇合点：trace 在调用之后按进程的掩码打印"进程号、调用名、返回值"，sandbox 在调用之前按掩码拒绝。sandbox 的路径白名单不能只在分发点检查，因为路径参数要等具体的内核函数读出来之后才知道，而且经过符号链接解析之后，真正访问的路径可能和参数不同。

**③ 帧指针回溯与用户态信号**

RISC-V 的 GCC 在 `-fno-omit-frame-pointer` 下让 `s0` 指向当前栈帧的顶部，返回地址存放在 `fp-8`，上一帧的帧指针存放在 `fp-16`。xv6 每个进程的内核栈只有一页，所以沿着帧指针链一直走到超出这一页，就回溯完了整个调用链。alarm 的原理是修改陷阱帧：时钟中断从用户态进入内核时，若计数到期，就把陷阱帧整体备份，再把 `epc` 改成用户的处理函数地址，返回用户态后处理函数就会运行；处理函数调用 `sigreturn()` 时内核恢复备份，被打断的代码从原处继续，所有寄存器都不变。

**④ Sv39 页表**

Sv39 用三级页表把 39 位虚拟地址映射到物理地址，每个页表项（PTE）的低 10 位是标志位。其中 `PTE_A`（第 6 位）由硬件在访问页时置位，pgaccess 读取并清除它；第 8、9 位是留给软件的保留位（RSW），COW 用其中一位作 `PTE_COW` 标记。第 1 级（L1）的页表项如果带有 R/W/X 位，就是叶子，直接映射一个 2 MiB 的超级页，减少页表页和 TLB 项的数量。

**⑤ 物理内存分配与写时复制**

原版 `kalloc` 用一条全局空闲链表和一把锁，多核同时分配时都在这把锁上自旋。每 CPU 空闲链表让每个 CPU 只碰自己的锁，代价是某个 CPU 的链表可能空了，而别的 CPU 还有空闲页，所以需要偷取。写时复制（COW）让 `fork` 只复制页表，父子进程共享物理页并都去掉写权限；任一方写入时触发存储缺页（`scause` = 15），内核再为它复制一页。一个物理页可能被多个页表引用，所以每页要有引用计数，降到 0 才能真正释放。

**⑥ 读写锁与写者饿死**

读写锁允许多个读者同时进入临界区，写者独占。如果读者只检查"当前有没有写者持锁"，那么读者源源不断时，写者永远等不到读者数降到 0，这就是写者饿死。写者优先的做法是让等待中的写者也能挡住新读者：写者先登记自己，新读者看到有写者登记就不进入。

**⑦ 双级间接块与符号链接**

xv6 的 inode 用 `addrs[]` 记录数据块号。块大小 1024 字节、块号 4 字节，一个间接块可以存 256 个块号。原版有 12 个直接块和 1 个一级间接块，文件最多 12 + 256 = 268 块。我们把一个直接块换成双级间接块：它指向一个块，其中每一项再指向一个一级间接块，于是最大文件变为 11 + 256 + 256 × 256 = 65803 块，`struct dinode` 的大小不变。符号链接是一种特殊文件，内容是目标路径，打开时内核读出目标路径再重新解析；链接可以指向链接，也可以形成环，所以解析要限制展开次数。

#### （2）设计与实现

**① 集成方法、顺序与模块划分**

我们先盘点了本地 `lab1`–`lab9`、`xv6-labs-2026` 和 `final-lab`，把每项功能的来源目录、分支、关键文件、测试程序和原来的通过情况写进 `doc/integrate/sources.md`。同一功能有多份实现时，我们选测试最完整、改动最小的一份。盘点发现两处原实验没有做完：sandbox 只做了掩码，没有路径白名单；读写锁只有原语和测试，没有应用到 `itable.lock`。这两项我们在集成时补全。

移植顺序按依赖关系安排：先做改动小、风险低的系统调用和 trap，再做内存（每 CPU 分配器、COW、超级页三者互相影响，按"分配器 → COW → 超级页对齐"的顺序），最后做文件系统，因为它改变磁盘格式，`fs.img` 必须重新生成。每完成一项，我们都运行该项的测试程序、快速回归 `usertests` 和全部调度测试，调度测试失败就先修好再继续。

目录结构保持 xv6 原有的 `kernel/ user/ mkfs/` 扁平布局，没有拆分子目录，因为 `Makefile`、`grade-lab-sched` 和学生骨架生成工具 `tools/mkskeleton` 都按 `kernel/sched_*.c` 这样的路径工作。模块划分通过文件名和 `doc/integrate/layout.md` 中的对照表体现：

| 模块 | 主要文件 |
|---|---|
| 调度（任务二） | `kernel/sched_core.c`、`kernel/sched_{orig,rr,prio,mlfq,percpu}.c`、`kernel/sched.h`、`kernel/sched_param.h` |
| 系统调用工具 | `kernel/syscall.c/.h`、`kernel/sysproc.c`、`kernel/sysinfo.h` |
| trap 与调试 | `kernel/trap.c`、`kernel/printk.c`（`backtrace`、`panic`） |
| 虚拟内存 | `kernel/vm.c`、`kernel/memlayout.h`、`kernel/riscv.h` |
| 物理内存 | `kernel/kalloc.c` |
| 锁与统计 | `kernel/spinlock.c/.h`、`kernel/stats.c`、`kernel/sprintf.c` |
| 文件系统 | `kernel/fs.c/.h`、`kernel/sysfile.c`、`kernel/file.h`、`mkfs/mkfs.c` |

系统调用 1–22 来自上游，23–29 被调度框架占用，任务一新增的调用从 30 开始按移植顺序编号，`doc/integrate/syscalls.md` 列出了完整的表：

| 编号 | 调用 | 来源 | 测试程序 |
|---|---|---|---|
| 30 | `trace(uint64 mask)` | syscall lab | `trace` |
| 31 | `sysinfo(struct sysinfo *)` | syscall lab | `sysinfotest` |
| 32 | `interpose(uint64 mask, const char *path)` | syscall lab（路径白名单为集成时补全） | `sandbox`、`sbtest` |
| 33、34 | `sigalarm`、`sigreturn` | traps lab | `alarmtest`、`alarmextra` |
| 35、36 | `vmprint`、`pgaccess` | pgtbl lab | `pgtbltest` |
| 37、38 | `pgpte`、`ksupernpte`（测试用） | pgtbl lab | `pgtbltest`、`pgtblextra` |
| 39 | `cpupin(int cpu)`（测试用） | lock lab | `kalloctest` |
| 40 | `rwlktest()`（内核自测） | lock lab | `rwlktest` |
| 41 | `symlink(target, path)` | fs lab | `symlinktest` |
| 42 | `kbacktrace(int what)` | 集成时新增 | `bttest` |

ugetpid 不需要系统调用，它直接读共享页。

**② 系统调用：trace、sysinfo 与 sandbox**

`struct proc` 新增 `trace_mask`、`sandbox_mask`、`sandboxed` 和 `sandbox_path`，都在 `kfork()` 中复制给子进程。两个掩码都是 64 位：第 n 位对应 n 号系统调用。任务一的调用编号到了 42，用 `argint` 读 32 位掩码会让 32 号以上的调用既无法跟踪也无法拦截，所以内核用 `argaddr` 读掩码，用户态的 `trace` 和 `sandbox` 命令用 `parsemask()`（`user/ulib.c`）解析十进制或 `0x` 开头的十六进制。`syscall()` 实际填写为：

```c
void
syscall(void)
{
  int num;
  struct proc *p = myproc();

  num = p->trapframe->a7;
  if (num > 0 && num < NELEM(syscalls) && syscalls[num]) {
    int blocked = 0;
    if (p->sandboxed && num < 64 && (p->sandbox_mask & (1ULL << num))) {
      // Path-taking syscalls with a non-"-" whitelist defer the check until
      // the kernel reads their path argument(s).
      if (!is_path_syscall(num) || !sandbox_has_whitelist(p))
        blocked = 1;
    }
    if (blocked) {
      p->trapframe->a0 = -1;
    } else {
      p->trapframe->a0 = syscalls[num]();
    }
    if (num < 64 && (p->trace_mask & (1ULL << num))) {
      const char *name = (num < NELEM(syscall_names) && syscall_names[num])
                           ? syscall_names[num]
                           : "unknown";
      printk("%d: syscall %s -> %ld\n", p->pid, name, p->trapframe->a0);
    }
  } else {
    printk("%d %s: unknown sys call %d\n", p->pid, p->name, num);
    p->trapframe->a0 = -1;
  }
}
```

名字表 `syscall_names[]` 覆盖 1–42 全部调用，包括调度框架的 23–29。被 sandbox 拦截的调用照样会被 trace 记录，返回值为 -1，这样在同一个进程上同时使用两者时，能看到哪些调用被拒绝了。

sandbox 的语义是：掩码中置位的调用被禁止；如果给出了路径白名单（不是 `"-"`），被禁止的路径类调用（`open`、`exec`、`unlink`、`chdir`、`mkdir`、`mknod`、`link`、`symlink`）在路径与白名单一致时放行。匹配规则是去掉开头的 `./` 后整串相等，不做前缀匹配。路径类调用的检查推迟到内核函数读出路径之后，由 `sandbox_path_allowed()` 完成：

```c
int
sandbox_path_allowed(int num, const char *path)
{
  struct proc *p = myproc();

  if (!p->sandboxed || num < 0 || num >= 64 ||
      (p->sandbox_mask & (1ULL << num)) == 0)
    return 1;
  if (!sandbox_has_whitelist(p))
    return 0;
  return strncmp(sandbox_norm_path(path), sandbox_norm_path(p->sandbox_path),
                 MAXPATH) == 0;
}
```

`sys_interpose()` 在进程已经受限时直接返回 -1，所以受限进程不能用新的、更宽的策略替换旧策略，它的子进程继承同样的限制。符号链接加入之后，`open` 会同时检查参数路径和解析后的真实路径，见 ⑧。

sysinfo 返回空闲内存字节数和非 `UNUSED` 的进程数。每 CPU 分配器之后，空闲内存要把所有 CPU 的链表加起来，`freemem()` 依次拿每个 `kmem[i].lock` 读 `nfree`，同一时刻只持有一把锁。

**③ trap 与调试：backtrace 与 alarm**

`riscv.h` 增加读取 `s0` 的 `r_fp()`。`backtrace()` 沿帧指针链回溯，限制在当前内核栈页之内，并检查对齐和单调性，防止栈被破坏时读到任意地址；它返回打印的帧数，供测试判断：

```c
int
backtrace(void)
{
  uint64 fp = r_fp();
  int n = 0;
  if (fp == 0)
    return 0;
  uint64 bottom = PGROUNDDOWN(fp - 1);
  uint64 top = bottom + PGSIZE;

  printk("backtrace:\n");
  while ((fp & 15) == 0 && fp >= bottom + 16 && fp <= top) {
    uint64 ra = *(uint64 *)(fp - 8);
    uint64 caller = *(uint64 *)(fp - 16);
    printk("%p\n", (void *)ra);
    n++;
    if (caller <= fp)
      break;
    fp = caller;
  }
  return n;
}

void
panic(char *s)
{
  panicking = 1;
  printk("panic: ");
  printk("%s\n", s);
  backtrace();
  panicked = 1; // freeze uart output from other CPUs
  for (;;)
    ;
}
```

traps lab 原来在 `sys_sleep()` 中调用 `backtrace()` 供 `bttest` 检查。这会让每次 `pause` 都打印回溯，干扰 `usertests` 和调度测试的输出匹配，所以我们去掉了这个调用，另加 42 号调用 `kbacktrace`：`kbacktrace(0)` 在系统调用路径上打印回溯并返回帧数，`bttest` 要求至少 3 帧（`sys_kbacktrace`、`syscall`、`usertrap`）；`kbacktrace(1)` 主动 panic，只在 `make PANICTEST=1` 编译时生效，默认编译下返回 -1，普通程序无法借它让内核停机。

alarm 在 `struct proc` 中增加间隔、计数、处理函数地址、陷阱帧备份 `alarm_saved` 和"正在处理"标志。调度框架把时钟中断里的 `yield()` 换成了 `sched_clock()`，由策略决定是否让出 CPU。我们把 alarm 的计数放在 `usertrap()` 时钟分支中 `sched_clock()` 之前：先改好陷阱帧，再交给调度器，这样即使本次时钟中断让出了 CPU，进程下次返回用户态时也会进入处理函数：

```c
  if (which_dev == 2) {
    // Count only user-mode timer ticks for sigalarm before sched_clock().
    if (p->alarm_interval > 0 && !p->alarm_active &&
        ++p->alarm_ticks >= p->alarm_interval) {
      p->alarm_saved = *p->trapframe;
      p->alarm_active = 1;
      p->alarm_ticks = 0;
      p->trapframe->epc = p->alarm_handler;
    }
    sched_clock();
  }
```

`alarm_active` 保证处理函数运行期间不会被再次调用。`sigreturn()` 恢复备份并返回原来的 `a0`，因为 `syscall()` 会把返回值写进 `a0`，返回其他值会破坏被打断代码的寄存器：

```c
uint64
sys_sigreturn(void)
{
  struct proc *p = myproc();

  if (!p->alarm_active)
    return -1;
  *p->trapframe = p->alarm_saved;
  p->alarm_active = 0;
  p->alarm_ticks = 0;
  // syscall() assigns our return value to p->trapframe->a0 after we return.
  return p->trapframe->a0;
}
```

**④ 页表：vmprint、pgaccess、ugetpid 与超级页**

vmprint 做成了 35 号系统调用，而不是在 `exec` 中无条件打印，否则每次启动 init 都会输出整张页表，干扰评分脚本的输出匹配。pgaccess 先检查输出缓冲区所在页都已映射且可写，再统计并清除 `PTE_A`：如果先清位、后 `copyout` 失败，访问位信息就丢了。

ugetpid 在 `memlayout.h` 中把 `USYSCALL` 定义为 `TRAPFRAME - PGSIZE`，并让用户地址空间上限 `UTOP` 等于 `USYSCALL`，`sbrk` 不能长到这一页。`allocproc()` 为每个进程分配这一页并写入 pid，`proc_pagetable()` 把它映射为用户只读：

```c
  // map the USYSCALL page read-only for ugetpid().
  if (mappages(pagetable, USYSCALL, PGSIZE, (uint64)(p->usyscall),
               PTE_R | PTE_U) < 0) {
    uvmunmap(pagetable, TRAPFRAME, 1, 0);
    uvmunmap(pagetable, TRAMPOLINE, 1, 0);
    uvmfree(pagetable, 0);
    return 0;
  }
```

用户态的 `ugetpid()` 直接读 `((struct usyscall *)USYSCALL)->pid`，不进入内核。`proc_freepagetable()` 只解除映射，页本身由 `freeproc()` 释放，因为 `exec()` 换页表时进程还要继续使用同一页。

pgtbl lab 的超级页作用于内核页表的直接映射区：`kvmmap()` 遇到 2 MiB 对齐且足够长的区间就写 L1 叶子 PTE，边缘部分退回 4 KiB 页。它由 `Makefile` 的 `SUPERPAGE ?= 1` 控制，`SUPERPAGE=0` 时编译为原版映射：

```c
static int
mappages_super(pagetable_t pagetable, uint64 va, uint64 sz, uint64 pa, int perm)
{
  if (sz == 0 || (va | pa | sz) % PGSIZE != 0)
    panic("mappages_super: alignment");
  while (sz > 0) {
    if (va % SUPERPGSIZE == 0 && pa % SUPERPGSIZE == 0 && sz >= SUPERPGSIZE) {
      pte_t *pte = walk_super(pagetable, va, 1);
      if (pte == 0)
        return -1;
      if (*pte & PTE_V)
        panic("mappages_super: remap");
      *pte = PA2PTE(pa) | perm | PTE_V;
      va += SUPERPGSIZE;
      pa += SUPERPGSIZE;
      sz -= SUPERPGSIZE;
    } else {
      if (mappages(pagetable, va, PGSIZE, pa, perm) != 0)
        return -1;
      va += PGSIZE;
      pa += PGSIZE;
      sz -= PGSIZE;
    }
  }
  return 0;
}
```

AGENT.md 中曾预计超级页会与 COW、每 CPU 分配器冲突，前提是用户页也使用超级页。我们采用的来源实验只对内核直接映射使用超级页，用户页仍是 4 KiB，COW 和分配器都不会遇到 2 MiB 的用户页，因此不需要"整块复制 2 MiB"或"拆成小页再 COW"的取舍。`walk()` 遇到 L1 叶子时直接返回它，`vmprint` 打印时标注 `superpage`。

**⑤ 每 CPU 物理内存分配器与偷取**

`kmem` 变成按 CPU 划分的数组，每项有自己的锁、空闲链表和空闲页数 `nfree`，并按 64 字节对齐，避免不同 CPU 的结构落在同一缓存行。COW 需要的引用计数 `refs[]` 是全局数组，按 `(pa - KERNBASE) / PGSIZE` 下标，用原子操作维护，不放在任何一把 `kmem` 锁之下：引用计数的增减发生在 `fork`、缺页、`kfree` 中，任何 CPU 都可能操作任何页，放进每 CPU 结构就要同时拿多把锁。

```c
#define LOCAL_RESERVE 8

struct {
  struct spinlock lock;
  struct run *freelist;
  uint nfree;
} __attribute__((aligned(64))) kmem[NCPU];

static int refs[(PHYSTOP - KERNBASE) / PGSIZE];
```

`kalloc()` 先在本 CPU 链表上分配；为空时偷取，并且一次偷一批，避免每次分配都跨 CPU。偷取分两轮：第一轮给被偷的 CPU 留下 `LOCAL_RESERVE` 页，避免把它刚释放的几页全部拿走、让它马上反过来偷；第二轮在内存真正紧张时把最后的页也取走。选受害者时先无锁读 `nfree` 跳过明显不够的 CPU，拿锁后再检查一次；把一批页摘下后先释放受害者的锁，再拿自己的锁挂上，所以同一时刻最多持有一把 `kmem` 锁，不会出现两个 CPU 互相偷、各持一把锁等待对方的死锁。`cpuid()` 之前 `push_off()` 关中断，防止取得 CPU 号之后被调度到别的 CPU：

```c
void *
kalloc(void)
{
  struct run *r;

  push_off();
  int id = cpuid();
  acquire(&kmem[id].lock);
  r = kmem[id].freelist;
  if (r) {
    kmem[id].freelist = r->next;
    __atomic_store_n(&kmem[id].nfree, kmem[id].nfree - 1, __ATOMIC_RELAXED);
  }
  release(&kmem[id].lock);

  // Pass 0 leaves LOCAL_RESERVE pages on the donor; pass 1 drains last pages.
  for (int pass = 0; !r && pass < 2; pass++) {
    uint reserve = pass == 0 ? LOCAL_RESERVE : 0;
    for (int offset = 1; !r && offset < NCPU; offset++) {
      int donor = (id + offset) % NCPU;
      if (__atomic_load_n(&kmem[donor].nfree, __ATOMIC_RELAXED) <= reserve)
        continue;
      acquire(&kmem[donor].lock);
      uint available = __atomic_load_n(&kmem[donor].nfree, __ATOMIC_RELAXED);
      uint count = 0;
      if (available > reserve) {
        count = available - reserve;
        if (reserve) {
          // Walk only the short retained prefix, not the stolen batch.
          struct run *last = kmem[donor].freelist;
          for (uint n = 1; n < reserve; n++)
            last = last->next;
          r = last->next;
          last->next = 0;
        } else {
          r = kmem[donor].freelist;
          kmem[donor].freelist = 0;
        }
        __atomic_store_n(&kmem[donor].nfree, reserve, __ATOMIC_RELAXED);
      }
      release(&kmem[donor].lock);
      if (r) {
        acquire(&kmem[id].lock);
        kmem[id].freelist = r->next;
        __atomic_store_n(&kmem[id].nfree, count - 1, __ATOMIC_RELAXED);
        release(&kmem[id].lock);
      }
    }
  }
  pop_off();

  if (r) {
    __atomic_store_n(&refs[pa2idx((uint64)r)], 1, __ATOMIC_RELEASE);
    memset((char *)r, 5, PGSIZE); // fill with junk
  }
  return (void *)r;
}
```

摘取时只沿保留的前 `LOCAL_RESERVE` 页走链表，整批偷走的部分不用遍历，所以一次偷取的开销与偷到的页数无关。`kfree()` 先把引用计数原子减 1，不为 0 就返回，为 0 才填垃圾值并挂回当前 CPU 的链表。

`kalloctest` 依赖 lock lab 的锁统计。我们移植了 `kernel/stats.c`、`kernel/sprintf.c` 和 `statistics` 设备，并给 `struct spinlock` 加上获取次数 `n` 和自旋次数 `nts`。调度框架在 `spinlock.c` 中另有两个加锁入口 `acquire_count()`（返回自旋次数，用于统计队列锁竞争）和 `tryacquire()`，我们把统计同样加进这两个函数，否则调度队列锁的竞争不会出现在统计里。`kalloctest` 还需要把子进程固定到指定 CPU 的 `cpupin()`，它与调度框架的配合见 ⑨。

**⑥ 写时复制 fork**

`uvmcopy()` 不再复制物理页：可写页在父子两边都去掉 `PTE_W`、加上 `PTE_COW`，只读页（代码段）直接共享，每映射一次就给物理页加一个引用：

```c
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;

  for (i = 0; i < sz; i += PGSIZE) {
    if ((pte = walk(old, i, 0)) == 0)
      continue; // page table entry hasn't been allocated
    if ((*pte & PTE_V) == 0)
      continue; // physical page hasn't been allocated
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    if (flags & PTE_W) {
      flags = (flags & ~PTE_W) | PTE_COW;
      *pte = PA2PTE(pa) | flags;
    }
    if (mappages(new, i, PGSIZE, pa, flags) != 0)
      goto err;
    kaddref(pa);
  }
  sfence_vma();
  return 0;

err:
  sfence_vma();
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}
```

上游 xv6 已经有懒分配：`sbrk` 只增加 `p->sz`，第一次访问时在 `vmfault()` 中分配。COW 和懒分配都发生在缺页处理中，我们把两者合并在 `vmfault()` 里：PTE 有效时是 COW 页，要复制；无效时是懒分配，要分配零页。COW 页的引用计数已经是 1 时（另一方已经复制走或已经退出），不必复制，直接恢复写权限：

```c
uint64
vmfault(pagetable_t pagetable, uint64 psz, uint64 va, int read)
{
  uint64 mem;

  if (va >= psz || va >= MAXVA)
    return 0;
  va = PGROUNDDOWN(va);
  pte_t *pte = walk(pagetable, va, 0);
  if (pte && (*pte & PTE_V)) {
    if (read || (*pte & (PTE_U | PTE_COW)) != (PTE_U | PTE_COW))
      return 0;
    uint64 oldpa = PTE2PA(*pte);
    uint flags = (PTE_FLAGS(*pte) | PTE_W) & ~PTE_COW;
    if (krefcount(oldpa) == 1) {
      *pte = PA2PTE(oldpa) | flags;
      sfence_vma();
      return oldpa;
    }
    mem = (uint64)kalloc();
    if (mem == 0)
      return 0;
    memmove((void *)mem, (void *)oldpa, PGSIZE);
    *pte = PA2PTE(mem) | flags;
    sfence_vma();
    kfree((void *)oldpa);
    return mem;
  }

  mem = (uint64)kalloc();
  if (mem == 0)
    return 0;
  memset((void *)mem, 0, PGSIZE);
  if (mappages(pagetable, va, PGSIZE, mem, PTE_W | PTE_U | PTE_R) != 0) {
    kfree((void *)mem);
    return 0;
  }
  sfence_vma();
  return mem;
}
```

缺页入口有两个。用户态写 COW 页时，`usertrap()` 在 `scause` 为 15 时调用 `vmfault()`；内核替用户写入（`copyout`，如 `read()` 把数据写进用户缓冲区）不经过缺页，所以 `copyout()` 在目标页没有 `PTE_W` 时主动调用 `vmfault()`，代码段等真正只读的页在其中返回 0，`copyout` 失败。缺页处理排在 `usertrap()` 中 `syscall` 和设备中断分支之后的 `else if` 链里：

```c
  } else if ((which_dev = devintr()) != 0) {
    // ok
  } else if ((r_scause() == 15 || r_scause() == 13) &&
             vmfault(p->pagetable, p->sz, r_stval(),
                     (r_scause() == 13) ? 1 : 0) != 0) {
    // Lazy allocation or COW fault repaired; retry faulting instruction.
  } else if (r_scause() == 15 && cow_wait(p, r_stval())) {
    // COW copy succeeded after waiting for memory; retry the instruction.
  } else {
    printk("usertrap(): unexpected scause 0x%lx pid=%d\n", r_scause(), p->pid);
```

最后一个分支 `cow_wait()` 是集成时为解决内存耗尽下的 COW 失败加的，原因见（4）问题 2：

```c
#define COW_WAIT_TICKS 20

static int
cow_wait(struct proc *p, uint64 va)
{
  if (!iscowpage(p->pagetable, va))
    return 0;
  uint start = ticks;
  while (ticks - start < COW_WAIT_TICKS && !killed(p)) {
    yield();
    if (vmfault(p->pagetable, p->sz, va, 0) != 0)
      return 1;
  }
  return 0;
}
```

**⑦ 写者优先读写自旋锁及其在 `itable.lock` 上的应用**

`struct rwspinlock` 有三个字段：`readers` 是临界区内的读者数，`writers` 是已登记（等待或持有）的写者数，`writer` 表示是否有写者持锁。写者的第一步就是把 `writers` 加 1，此后新读者一律等待，这是防止写者饿死的关键；写者之间用 `writer` 上的比较交换互斥，拿到之后再等已进入的读者全部离开。读者先等 `writers` 为 0，加入后再检查一次，因为在"检查"和"加入"之间可能有写者登记，这时读者退出重来，把机会让给写者：

```c
static void
read_acquire_inner(struct rwspinlock *rwlk)
{
  for (;;) {
    while (__atomic_load_n(&rwlk->writers, __ATOMIC_SEQ_CST) != 0)
      ;
    __atomic_fetch_add(&rwlk->readers, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&rwlk->writers, __ATOMIC_SEQ_CST) == 0)
      return;
    __atomic_fetch_sub(&rwlk->readers, 1, __ATOMIC_SEQ_CST);
  }
}

static void
write_acquire_inner(struct rwspinlock *rwlk)
{
  __atomic_fetch_add(&rwlk->writers, 1, __ATOMIC_SEQ_CST);
  uint expected;
  do {
    expected = 0;
  } while (!__atomic_compare_exchange_n(&rwlk->writer, &expected, 1, 0,
                                        __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
  while (__atomic_load_n(&rwlk->readers, __ATOMIC_SEQ_CST) != 0)
    ;
}
```

外层的 `read_acquire()`/`write_acquire()` 先 `push_off()` 关中断，释放时 `pop_off()`，与普通自旋锁一致，防止持锁期间被中断处理程序抢占而在同一 CPU 上死锁。这种写者优先的代价是：写者源源不断时读者可能饿死。`itable` 上写操作（分配空槽、回收最后一个引用）远少于读操作，我们接受这个取舍。

`itable.lock` 保护内存 inode 表的 `dev`、`inum` 和 `ref`。`iget()` 的绝大多数调用是命中已缓存的 inode，只需查找加引用，这部分可以并发。我们让 `ref` 用原子操作修改，于是查找和增加引用都可以在读锁下完成；未命中时释放读锁、拿写锁，并且必须**重新扫描**，因为在两把锁之间另一个进程可能已经为同一个 inode 分配了槽：

```c
static struct inode *
iget(uint dev, uint inum)
{
  struct inode *ip, *empty;

  // Fast path: scan under read lock; atomic ref increment prevents freeing
  // because iput() must hold write_acquire before dropping ref from 1 to 0.
  read_acquire(&itable.lock);
  for (ip = &itable.inode[0]; ip < &itable.inode[NINODE]; ip++) {
    if (__atomic_load_n(&ip->ref, __ATOMIC_ACQUIRE) > 0 && ip->dev == dev &&
        ip->inum == inum) {
      __atomic_fetch_add(&ip->ref, 1, __ATOMIC_ACQ_REL);
      read_release(&itable.lock);
      return ip;
    }
  }
  read_release(&itable.lock);

  // Miss: acquire write lock and re-scan in case a concurrent writer inserted
  // (dev, inum) while we released the read lock.
  write_acquire(&itable.lock);
  empty = 0;
  for (ip = &itable.inode[0]; ip < &itable.inode[NINODE]; ip++) {
    if (ip->ref > 0 && ip->dev == dev && ip->inum == inum) {
      __atomic_fetch_add(&ip->ref, 1, __ATOMIC_ACQ_REL);
      write_release(&itable.lock);
      return ip;
    }
    if (empty == 0 && ip->ref == 0)
      empty = ip;
  }

  if (empty == 0)
    panic("iget: no inodes");

  ip = empty;
  ip->dev = dev;
  ip->inum = inum;
  __atomic_store_n(&ip->ref, 1, __ATOMIC_RELEASE);
  ip->valid = 0;
  write_release(&itable.lock);

  return ip;
}
```

读锁下的原子加法之所以安全，在于 `iput()` 把 `ref` 从 1 降到 0 必须持写锁：持读锁的 `iget()` 看到 `ref > 0` 时，这个槽不可能同时被回收或改作他用。`iput()` 在 `ref > 1` 时用比较交换在读锁下减 1；可能是最后一个引用时改拿写锁再判断，若 inode 已无链接，还要在释放写锁后截断文件、最后在锁外清除磁盘上的 inode：

```c
void
iput(struct inode *ip)
{
  // Non-last reference can be dropped concurrently under the read lock.
  read_acquire(&itable.lock);
  for (;;) {
    int r = __atomic_load_n(&ip->ref, __ATOMIC_ACQUIRE);
    if (r <= 1)
      break;
    if (__atomic_compare_exchange_n(&ip->ref, &r, r - 1, 0, __ATOMIC_ACQ_REL,
                                    __ATOMIC_RELAXED)) {
      read_release(&itable.lock);
      return;
    }
  }
  read_release(&itable.lock);

  // Potentially dropping the last reference: acquire write lock and re-check.
  write_acquire(&itable.lock);

  // Last reference of an unlinked inode? Capture dev/inum before ref--,
  // since once ref hits 0, ip may be recycled by a concurrent iget().
  int last = (__atomic_load_n(&ip->ref, __ATOMIC_ACQUIRE) == 1 && ip->valid &&
              ip->nlink == 0);
  uint dev = ip->dev, inum = ip->inum;

  if (last) {
    // ip->ref == 1 means no other process can have ip locked.
    acquiresleep(&ip->lock);
    write_release(&itable.lock);

    itrunc(ip); // free the data blocks (type stays nonzero on disk)
    ip->valid = 0;

    releasesleep(&ip->lock);

    write_acquire(&itable.lock);
  }

  __atomic_sub_fetch(&ip->ref, 1, __ATOMIC_ACQ_REL);
  write_release(&itable.lock);

  if (last)
    ifree(dev, inum); // now clear type on disk: inum becomes allocatable
}
```

`ifree()` 放在最后执行：先让 `ref` 降到 0，再把磁盘 inode 的类型清零。顺序反过来的话，`ialloc()` 可能在 `ref` 还是 1 时就把这个 inode 号分配给新文件，`iget()` 随即命中这个正在回收的旧槽。读写锁中自旋等待，不能睡眠，所以截断文件（要读写磁盘、会睡眠）必须在释放写锁之后做，期间用 inode 的睡眠锁保护。

**⑧ 文件系统：双级间接块与符号链接**

`kernel/fs.h` 中 `NDIRECT` 改为 11，`addrs[]` 长度为 `NDIRECT + 2`，最后一项是双级间接块，`MAXFILE` 为 11 + 256 + 65536 = 65803 块，`struct dinode` 仍是 64 字节，能整除 `BSIZE`。`mkfs` 与内核共用这个头文件，所以改动后要 `make clean` 重新生成 `fs.img`。`bigfile` 要写 65803 块，我们把 `FSSIZE` 从 4000 改为 200000（`fs.img` 约 200 MB）。`bmap()` 中双级间接部分实际填写为：

```c
  if (bn < NDOUBLE) {
    // Doubly-indirect: root[first] -> level-1 indirect[second] -> data block.
    uint first = bn / NINDIRECT;
    uint second = bn % NINDIRECT;

    if ((addr = ip->addrs[NDIRECT + 1]) == 0) {
      addr = balloc(ip->dev);
      if (addr == 0)
        return 0;
      ip->addrs[NDIRECT + 1] = addr;
    }
    bp = bread(ip->dev, addr);
    a = (uint *)bp->data;
    if ((addr = a[first]) == 0) {
      addr = balloc(ip->dev);
      if (addr == 0) {
        brelse(bp);
        return 0;
      }
      a[first] = addr;
      log_write(bp);
    }
    brelse(bp);

    bp = bread(ip->dev, addr);
    a = (uint *)bp->data;
    if ((addr = a[second]) == 0) {
      addr = balloc(ip->dev);
      if (addr) {
        a[second] = addr;
        log_write(bp);
      }
    }
    brelse(bp);
    return addr;
  }
```

每读完一级就 `brelse`，同一时刻只持有一个缓冲块，避免在缓冲区紧张时占住两块。修改了的间接块都要 `log_write`，否则崩溃恢复后块号会丢失。`itrunc()` 对称地遍历两级，先释放数据块，再释放一级间接块，最后释放双级间接块本身。

符号链接新增文件类型 `T_SYMLINK` 和打开标志 `O_NOFOLLOW`。`sys_symlink()` 只创建一个内容为目标路径的 inode，不检查目标是否存在。路径解析 `namex_follow()` 改成迭代：遇到符号链接（是路径中间的分量，或是最后一个分量且需要跟随）就读出目标，把剩余路径接在后面，重新解析；绝对路径的目标从根目录重新开始。展开次数超过 `NSYMLINK`（10）即失败，环形链接因此返回 -1 而不是死循环：

```c
    if (next->type == T_SYMLINK && (follow || *rest != 0)) {
      n = next->size;
      if (++links > NSYMLINK || n <= 0 || n >= MAXPATH ||
          readi(next, 0, (uint64)target, 0, n) != n) {
        iunlockput(next);
        iput(ip);
        return 0;
      }
      target[n] = 0;
      iunlockput(next);

      tail = strlen(rest);
      if (n + (tail ? 1 + tail : 0) >= MAXPATH) {
        iput(ip);
        return 0;
      }
      if (tail) {
        target[n++] = '/';
        memmove(target + n, rest, tail + 1);
      }
      if (target[0] == '/') {
        iput(ip);
        ip = iget(ROOTDEV, ROOTINO);
        is_abs = 1;
        ...
      }
      safestrcpy(pending, target, sizeof(pending));
```

我们用迭代而不是 lab 常见的递归，是因为内核栈只有一页，每层递归都带两个 `MAXPATH` 大小的数组。解析过程中，`namex_follow()` 同时维护一个规范化的真实路径 `resolved`（处理 `.`、`..` 和链接目标），sandbox 用它判断白名单。`sys_open()` 对参数路径和解析后的路径都做检查：

```c
  if (!sandbox_path_allowed(SYS_open, path))
    return -1;
  ...
    if ((ip = namei_follow(path, !(omode & O_NOFOLLOW), resolved,
                           sizeof(resolved))) == 0) {
      end_op();
      return -1;
    }
    if (resolved[0] == '\0' || !sandbox_path_allowed(SYS_open, resolved)) {
      iput(ip);
      end_op();
      return -1;
    }
```

只检查参数路径时，受限进程可以先创建一个指向禁止文件、名字却恰好等于白名单的链接，再打开它；检查解析后的路径之后，这条路被堵住了。真实路径过长、无法完整记录时 `resolved` 为空串，按拒绝处理。

**⑨ 与调度框架的交叉点**

调度框架改过的位置是移植中最容易出错的地方。前面已经提到两处：alarm 计数必须放在 `sched_clock()` 之前，不能恢复成 `yield()`；锁统计要覆盖框架的 `acquire_count()` 和 `tryacquire()`。第三处是 `cpupin()`。`kalloctest` 和 `rwlktest` 都假设"每个 CPU 上一个子进程"，lab 中的实现只在原版的扫描式调度里跳过固定在别的 CPU 上的进程，而 `rr`、`prio`、`mlfq` 用全局队列，根本不看 `pincpu`。我们在框架的 `scheduler()` 中统一兜底：策略选出一个固定在别处的进程时，把它还给策略，让它保持就绪，由它固定的 CPU 去取；连续还回 `NPROC` 次说明本 CPU 没有别的事可做，就 `wfi` 等中断，不在队列锁上空转：

```c
    if (p->pincpu && p->pincpu != c) {
      cur_policy->enqueue(p, ENQ_YIELD);
      release(&p->lock);
      if (++bounced >= NPROC) {
        bounced = 0;
        asm volatile("wfi");
      }
      continue;
    }
    bounced = 0;
```

`percpu` 策略在入队时直接放进固定的 CPU 的队列，偷取时跳过被固定的进程（见 2.3.2）。`sys_cpupin()` 设置 `pincpu` 后以 `ENQ_YIELD` 让出 CPU，让进程立即迁移过去。

**⑩ 构建开关与一键测试**

`Makefile` 把移植来的测试程序归入 `LAB_TEST_PROGS` 组再加入 `UPROGS`，新增两个编译开关：`SUPERPAGE`（默认 1）和 `PANICTEST`（默认 0，打开后 `bttest panic` 才能触发 panic）。我们编写了 `grade-lab-integrate`，它复用 `grade-lab-sched` 的运行器（每个测试单独超时、挂起后重启 QEMU、检测 panic），按内核配置把测试分组：

| 套件 | 配置 | 测试 |
|---|---|---|
| `task1-orig-cpu3` | `SCHED=orig CPUS=3` | trace、trace_high、sysinfotest、sandbox 的 6 个场景、bttest、alarmtest、alarmextra、pgtbltest、pgtblextra、cowtest、cowextra、kalloctest、itablerwtest、symlinktest、lab9test（共 20 项） |
| `task1-percpu-cpu3` | `SCHED=percpu CPUS=3` | 与并发相关的 7 项：sysinfotest、alarmtest、cowtest、kalloctest、itablerwtest、symlinktest、sandbox_fork |
| `task1-rr-cpu3` | `SCHED=rr CPUS=3` | kalloctest、cowtest（检验 cpupin 的框架兜底） |
| `task1-orig-cpu4`、`task1-percpu-cpu4` | `CPUS=4` | rwlktest（要求至少 4 核） |
| `task1-nosuperpage` | `SUPERPAGE=0` | `ksuper_test` 必须失败，证明开关确实关掉了超级页 |
| `task1-panic` | `PANICTEST=1` | `bttest panic`：panic 之后打印回溯 |
| `--slow` | `SCHED=orig CPUS=3` | bigfile |

`test-xv6.py` 原来对整个 `usertests` 设 300/600 秒的总时限，`FSSIZE` 改为 200000 后 `writebig` 一项就要几分钟，我们改为每个测试单独计时（默认 1800 秒，`--test-timeout` 可调），另设整体上限。GitHub Actions 在每次提交时运行格式检查、快速 `usertests`、`grade-lab-sched` 和 `grade-lab-integrate`。

#### （3）测试及结果

**① 测试方法**

每项功能都用它来源实验的测试程序检验，原程序检查不到的地方我们补充了测试：`sbtest` 增加了 `escape`（受限进程试图放宽策略）、`forkpath`（白名单被子进程继承）、`symlink`（用软链接绕过白名单）和 `highmask`（拦截 32 号以上的调用）；`trace_high` 跟踪 41 号 `symlink`；`itablerwtest` 让多个进程并发 `open`/`stat`、同时有进程创建和删除文件，检查读写锁化的 `itable` 不死锁、不丢 inode；`nosuperpage` 和 `panic` 两个套件检验编译开关本身。完整的 `usertests` 负责检查集成后原有功能没有被破坏，其中 `concreate`、`fourfiles`、`createdelete` 等并发文件测试同时检验 `itable.lock` 的改造。

**② 各功能的测试结果**

以下输出均在 `make qemu SCHED=percpu CPUS=3`（rwlktest 为 `CPUS=4`）下实际运行得到，数值每次运行略有不同。

trace 与 sysinfo：

```
$ trace 32 grep hello README
3: syscall read -> 1023
3: syscall read -> 965
3: syscall read -> 453
3: syscall read -> 0
$ trace 0x20000000000 ln -s README rl
4: syscall symlink -> 0
$ sysinfotest
OK (freemem=133140480, nproc=3)
```

> 【截图 1-1】`make qemu SCHED=percpu CPUS=3`，依次运行 `trace 32 grep hello README`、`trace 0x20000000000 ln -s README rl`、`sysinfotest`。应能看到 4 行 `syscall read`、1 行 `syscall symlink -> 0` 和 `OK (freemem=…, nproc=…)`。

sandbox（掩码 `0x800` 即第 11 位 `getpid`；`0x8000` 即第 15 位 `open`）：

```
$ sandbox 0x800 - sbtest getpid
sbtest: getpid ret -1
sbtest: alive
$ sandbox 0x8000 README sbtest forkpath
sbtest: forkpath child README ok
sbtest: forkpath child cat denied
$ sbtest symlink
sbtest: symlink bypass blocked
$ sbtest highmask
sbtest: highmask symlink -1 sigalarm -1 getpid ok
```

> 【截图 1-2】同一配置下运行上面 4 条命令。重点是：被拦截的 `getpid` 返回 -1 但进程继续运行；白名单内的 `README` 可以打开、白名单外的 `cat` 被拒绝；通过软链接绕过被阻止；41 号、33 号调用被拦截。

backtrace 与 alarm：

```
$ bttest
backtrace:
0x00000000800044b0
0x0000000080003dd8
0x0000000080003968
0x0000003ffffff09c
test bttest: OK (4 frames)
$ alarmtest
test0 start
...............................................alarm!
test0 passed
test1 start
.....alarm!
...
test1 passed
test2 start
.....................................................alarm!
test2 passed
test3 start
test3 passed
```

> 【截图 1-3】运行 `bttest`，然后退出 QEMU，在宿主机上运行 `riscv64-linux-gnu-addr2line -e kernel/kernel 0x00000000800044b0 0x0000000080003dd8 0x0000000080003968`（地址换成实际输出），三行分别落在 `sysproc.c`（`sys_kbacktrace`）、`syscall.c`（`syscall`）、`trap.c`（`usertrap`）。两部分放在同一张截图里。

> 【截图 1-4】`make clean && make qemu PANICTEST=1`，运行 `bttest panic`。应看到 `panic: bttest: deliberate panic (PANICTEST=1)` 之后紧跟 `backtrace:` 和若干地址，内核停机。这张图证明 backtrace 挂在 `panic()` 上。

> 【截图 1-5】运行 `alarmtest`，应看到 `test0`–`test3` 全部 `passed`。

页表（`pgtbltest` 的输出节选）：

```
vmprint_test starting
page table 0x0000000087fae000
 ..0x0000000000000000: pte 0x0000000021fd2001 pa 0x0000000087f48000
 .. ..0x0000000000000000: pte 0x0000000021fd1c01 pa 0x0000000087f47000
 .. .. ..0x0000000000000000: pte 0x0000000021fd245b pa 0x0000000087f49000 RXU
 ...
 .. .. ..0x0000003fffffd000: pte 0x0000000021fe1413 pa 0x0000000087f85000 RU
 .. .. ..0x0000003fffffe000: pte 0x0000000021fd04c7 pa 0x0000000087f41000 RW
 .. .. ..0x0000003ffffff000: pte 0x0000000020002c4b pa 0x000000008000b000 RX
vmprint_test: done
pgaccess_test starting
pgaccess_test: OK
ugetpid_test starting
  parent: getpid()=12, ugetpid()=12
  ...
  all 64 children matched (first 3 shown)
ugetpid_test: OK
ksuper_test starting
  kernel L1/L2 leaf PTEs: 95 (required >= 93)
  kernel L0 leaf PTEs:   580 (required <= 1610)
ksuper_test: OK
pgtbltest: all tests succeeded
```

`0x3fffffd000` 一行就是 USYSCALL 页，权限只有 `RU`；它上面是陷阱帧（`RW`，无 `U`）和蹦床页（`RX`）。内核页表中有 95 个 L1/L2 叶子 PTE，说明直接映射区大部分用了 2 MiB 超级页，4 KiB 叶子只有 580 个。

> 【截图 1-6】运行 `pgtbltest`，截取 `vmprint_test` 的页表和最后的 `pgtbltest: all tests succeeded`。

> 【截图 1-7】超级页的对照：分别在默认配置和 `make clean && make qemu SUPERPAGE=0` 下运行 `pgtbltest`，截取 `ksuper_test` 的两行计数。关掉超级页后 L1/L2 叶子数为 0，4 KiB 叶子增加到 49220 个，`ksuper_test` 失败；同样的物理内存需要的叶子 PTE 多了约 72 倍。

COW 与每 CPU 分配器：

```
$ cowtest
simple: ok
simple: ok
three: ok
three: ok
three: ok
file: ok
forkfork: ok
ALL COW TESTS PASSED
$ kalloctest
start test1
test1 results:
--- lock kmem stats
lock: kmem: #test-and-set 704 #acquire() 55897
lock: kmem: #test-and-set 684 #acquire() 372530
lock: kmem: #test-and-set 565 #acquire() 256497
...
--- top 5 contended locks:
lock: proc: #test-and-set 3286046 #acquire() 509888
lock: wait_lock: #test-and-set 2909514 #acquire() 4506
...
tot= 1953
test1 OK
start test2
total free number of pages: 32441 (out of 32768)
..........
test2 OK
start test3
..........child done 10000
test3 OK
start test4
...
test4 OK
```

`kalloctest` 中 3 个 CPU 共约 68 万次 `kmem` 加锁只自旋了 1953 次，最大的竞争来自 `proc` 和 `wait_lock`，分配器已经不是瓶颈。test2 统计到 32441 个空闲页，说明各 CPU 链表的空闲页之和完整，偷取没有丢页。

> 【截图 1-8】运行 `cowtest`，应看到 `ALL COW TESTS PASSED`。

> 【截图 1-9】运行 `kalloctest`，截取 test1 的 `kmem` 统计和 `tot=`，以及 test2–test4 的 `OK`。

读写锁（`CPUS=4`）与文件系统：

```
$ rwlktest
rwspinlock_test: step 1: initrwlock
rwspinlock_test: step 2: concurrent read_acquire
...
rwspinlock_test: step 6: writer priority test
...
rwspinlock_test: step 31: done
rwlktest: 4/4 CPUs succeeded
$ itablerwtest
itablerwtest: OK
$ symlinktest
Start: test symlinks
test symlinks: ok
Start: test concurrent symlinks
test concurrent symlinks: ok
$ ln -s /a /b
$ ln -s /b /a
$ cat /a
cat: cannot open /a
```

> 【截图 1-10】`make qemu SCHED=percpu CPUS=4`，运行 `rwlktest` 和 `itablerwtest`。应看到 `rwlktest: 4/4 CPUs succeeded` 和 `itablerwtest: OK`。

> 【截图 1-11】运行 `symlinktest`，再手工制造环形链接 `ln -s /a /b`、`ln -s /b /a`、`cat /a`，应看到 `cannot open /a`，系统不挂起。

> 【截图 1-12】运行 `bigfile`（约 2–5 分钟），应看到 `wrote 65803 blocks` 和 `bigfile done; ok`。

**③ 回归测试结果**

> 【截图 1-13】宿主机上运行 `./grade-lab-integrate`，截取 7 个套件的结果和最后的 `Score: 33/33`。

> 【截图 1-14】宿主机上运行 `./test-xv6.py usertests`，截取最后的 `ALL TESTS PASSED`（约 30–60 分钟）。

| 测试 | 结果 |
|---|---|
| `./grade-lab-integrate`（7 种配置、33 项） | 33/33 |
| `./grade-lab-integrate --slow`（bigfile） | （本地运行后填写） |
| `./grade-lab-sched`（全部调度测试） | 218/218 |
| `./grade-lab-sched -p percpu --usertests`（percpu 下 1 核、3 核 `usertests`） | 79/79 |
| `./test-xv6.py usertests`（完整 `usertests`） | （本地运行后填写） |
| `./test-xv6.py crash`（日志崩溃恢复、孤儿 inode 回收） | 全部通过 |
| GitHub Actions（Ubuntu、macOS） | 通过 |

集成没有破坏任务二：修改了 `sched_core.c` 和 `sched_percpu.c` 之后，218 项调度测试仍然全部通过。

#### （4）异常结果与排查分析

**问题 1：`kalloctest` 读统计信息时内核 panic**

`kalloctest` 单独运行时通过，在运行过 `usertests` 中用到 pipe 的测试之后再运行，内核 panic：`scause=0xd`（读访问缺页），`stval=0x0101010101010101`。`0x01` 正是 `kfree()` 填进已释放页的垃圾值，说明内核在读一个已经释放的页。backtrace 指向 `statistics` 设备遍历锁登记表时的 `strncmp`。lock lab 为了统计，让 `initlock()` 把每把锁登记进全局表 `locks[]`，配套的 `freelock()` 在锁所在的内存释放前注销。pipe 的锁嵌在 `struct pipe` 里，`pipeclose()` 释放这一页时没有调用 `freelock()`，表中留下了指向已释放页的指针。凡是锁所在的内存会被释放的地方都要先调用 `freelock()`，移植时漏掉了 pipe 这一处。我们在 `pipeclose()` 的 `kfree(pi)` 之前加上 `freelock(&pi->lock)`。这个缺陷只有在"先创建并释放过 pipe、再读统计"时才出现，单项测试的顺序恰好绕开了它。

**问题 2：`kalloctest` test3 在 percpu、rr 调度下必然失败**

`SCHED=orig` 下 `kalloctest` 全部通过，`SCHED=percpu` 和 `SCHED=rr` 下 test3 必然失败，输出 `usertrap(): unexpected scause 0xf`，出错地址在用户栈上，随后 `a child failed`。`scause` 为 15 是存储缺页，又发生在栈上，指向 COW：test3 让一个进程反复把空闲内存全部 `sbrk` 走再还回来，另一个进程同时反复 `fork`。没有 COW 时，`fork` 当场复制，内存不够就返回 -1，测试能处理；有了 COW，复制推迟到 fork 之后子进程第一次写栈，如果恰好赶上另一个进程占满内存，`vmfault()` 中 `kalloc()` 失败，`usertrap()` 只能杀死进程。在 orig 下两个进程的交替节奏碰巧错开了这个窗口，换成别的调度策略就暴露出来。

内存短缺在这里是暂时的，占用内存的进程很快会释放。我们加了 `cow_wait()`：COW 页的写缺页分配失败时，进程让出 CPU，之后重试，最多等 20 个 tick，进程被杀时立即放弃；非 COW 页的非法访问仍然直接杀死进程。等待只放在 `usertrap()` 中，因为这里不持有任何锁；`copyout()` 可能在持有自旋锁时被调用（如 `piperead`），在那里让出 CPU 会死锁，所以它仍然立即失败返回 -1。修改后 `kalloctest` 在 orig、percpu、rr 三种调度下都通过。

**问题 3：sandbox 和 trace 无法处理 32 号以上的系统调用**

`sys_interpose()` 原来用 `argint` 读掩码，只有 32 位，任务一新增的 32–42 号调用（`interpose` 本身、`sigalarm`、`symlink` 等）无法被拦截。这在来源实验中不是问题，那时调用号不超过 31；编号顺延到 30 之后才出现。我们把内核侧改为 `argaddr` 读 64 位，用户态的 `interpose()` 原型改为 `uint64` 参数，命令行解析支持 `0x` 开头的十六进制，并用 `sbtest highmask` 验证 41 号、33 号调用被拦截而 `getpid` 不受影响。trace 有完全相同的问题，我们按同样的方法修改，并加入 `trace_high` 测试。

**问题 4：`cpupin` 在全局队列的调度策略下无效**

在 `rr`、`prio`、`mlfq` 下，`kalloctest` test4 的"每个 CPU 一个子进程"不成立：lab 中的 `cpupin` 只在原版扫描式调度中生效，而这三个策略从全局队列取进程，不检查 `pincpu`。另外 `sys_cpupin()` 调用的是 `sched_yield(1)`，1 是 `ENQ_NEW`，注释却写着 `ENQ_YIELD`，在 percpu 下会把进程当作新进程放到负载最轻的 CPU。我们在框架层统一处理（见（2）⑨），改正了入队标志，并让 `percpu_steal()` 跳过被固定的进程；如果最高非空层全部被固定，就看下一层。

**问题 5：`rwlktest` 偶发 3/4**

在 CI 和本地连续运行中，`rwlktest` 大约每 17 次出现一次 `3/4 CPUs succeeded`，失败信息都是 `reader sneaked ahead of second waiting writer`，出现在多写者优先测试中。这一步的设计是：CPU 1 和 CPU 2 先后以写者身份请求锁，CPU 3 先 `long_delay()` 两次，然后以读者身份请求，测试期望读者排在两个写者之后。我们的 `write_acquire()` 第一条指令就把 `writers` 加 1，因此读者只可能越过"还没有调用 `write_acquire()`"的写者。QEMU 的每个虚拟 CPU 是宿主机上的一个线程，宿主机负载高时，CPU 1 对应的线程可能被挂起几毫秒，超过 CPU 3 忙等的时间，此时 CPU 1 确实还没有到达，读者先拿到锁符合写者优先的语义。测试的时序假设在虚拟化环境下不总成立。我们没有修改测试的判据，而是在 `grade-lab-integrate` 中对这两个 4 核套件最多重试 3 次，重试后通过时在结果中注明 `on attempt k`；按 1/17 的失败率，连续 3 次失败的概率约为 2×10⁻⁴。

**问题 6：`usertests` 中两项测试与 USYSCALL 页冲突**

`lazy_copy` 测试列出了一组"读写都应失败"的地址，其中包括 `0x3fffffd000`。这一页现在是 USYSCALL 页，用户可读，于是 `write(fd, 0x3fffffd000, …)`（内核从这一页读出数据）会成功，这正是 ugetpid 的设计。`lazy_sbrk` 测试假设用户地址空间的上限是 `TRAPFRAME`，现在是 `UTOP = USYSCALL`。这两处是上游测试对地址空间布局的假设，我们以本仓库的 `usertests.c` 为基础，只修改这两处：从地址表中去掉 `0x3fffffd000`（`read()` 写入这一页仍然会失败），并把 `TRAPFRAME - PGSIZE` 改为 `UTOP - PGSIZE`。

**问题 7：完整 `usertests` 超时**

`FSSIZE` 改为 200000 之后，`writebig` 要把文件写到 `MAXFILE`，`diskfull` 要写满整个磁盘，在 QEMU 中单项就要几分钟到几十分钟，`test-xv6.py` 原来的总时限必然超时，表现为测试"失败"，但内核并没有出错。我们把超时改为对每个测试单独计时（见（2）⑩），挂起的测试仍能被发现，正常但耗时长的测试可以跑完。

---

### 2.3.2 任务二：优化进程调度（完成人：高安程）

#### （1）多级反馈队列与多核调度：技术原理分析

**① xv6 原版的调度机制**

xv6 的每个 CPU 都在 `scheduler()` 里循环：从 `proc[0]` 开始扫描进程表，遇到第一个 `RUNNABLE` 的进程，就用 `swtch` 切换到它的内核栈。进程要放弃 CPU 时（时钟中断里调用 `yield()`、`sleep()`、`exit()`），经由 `sched()` 再用 `swtch` 切回调度器。上下文 `struct context` 只保存被调用者保存寄存器（`ra`、`sp`、`s0`–`s11`），进程的上下文存在 `p->context`，调度器的存在 `cpu->context`。

`p->lock` 跨越 `swtch` 持有：进程在持有 `p->lock` 时修改自己的状态并切换到调度器，由调度器释放；调度器在持有 `p->lock` 时切换到进程，由进程释放。另一个 CPU 必须先拿到这把锁才能运行同一个进程，而那时上下文已经保存好，所以同一个进程不会同时在两个 CPU 上运行。每个 hart 都会收到时钟中断，`usertrap`/`kerneltrap` 收到后调用 `yield()`，所以原版是抢占式的，时间片固定为 1 tick。

原版有四点不足。它没有就绪队列，每次选择都要扫描整个进程表；每次都从头扫描，并不是严格的轮转；时间片固定，进程之间没有优先级，交互进程和计算进程一视同仁；多核下所有 CPU 共用一张进程表，同一个进程几乎每次都换 CPU 运行，在 3 核上运行 5 个计算进程，相邻两次运行不在同一 CPU 上的情况接近 50 次（见【截图 2-8】）。

**② 多级反馈队列（MLFQ）**

调度器通常不知道一个进程还要运行多久，所以无法直接做"短作业优先"。MLFQ 根据进程过去的行为推测它的类型：用完时间片的进程可能是计算密集的，把它降到低优先级；很快就主动睡眠的进程可能是交互式的，让它留在高优先级。规则与 OSTEP 第 8 章一致：

| 规则 | 内容 | 目的 |
|---|---|---|
| 1 | 高层的进程先运行 | 交互进程响应快 |
| 2 | 同层进程轮转 | 同类进程公平 |
| 3 | 新进程进入最高层 | 先假设它是短作业 |
| 4 | 第 k 层的配额为 `MLFQ_SLICE0 << k` 个 tick；在一层累计用完配额就降一层，睡眠不重置配额 | 计算进程沉到下层，并用长时间片减少切换；"在配额用完前主动睡眠"的进程无法赖在高层（防刷级） |
| 5 | 每 `MLFQ_BOOST` 个 tick，所有进程回到最高层 | 防止下层进程饿死，并让行为改变了的进程重新分类 |

![图 1  多级反馈队列（MLFQ）的五条规则](figures/fig1-mlfq.png)

*图 1  多级反馈队列（MLFQ）的五条规则*

**③ 多处理器调度**

把单核 MLFQ 直接搬到多核（全局一套队列、一把锁），会遇到锁竞争和缓存亲和性两个问题：所有 CPU 的每次入队、出队都抢同一把锁，核数越多竞争越严重；进程每次从全局队列被任意一个 CPU 取走，经常换 CPU 运行，之前 CPU 缓存中的数据作废。每 CPU 就绪队列解决了这两个问题，但带来了负载不均衡：一个 CPU 的队列空了，另一个 CPU 的队列里还有进程在等。常见的解决办法是**工作窃取**（work stealing），即空闲 CPU 主动从其他 CPU 的队列里拿走进程。

xv6 还有一个特殊约束：**没有处理器间中断（IPI）**。空闲 CPU 执行 `wfi` 睡下后，只有它自己的下一个时钟中断（最多 1 tick，约 100 ms）才能把它唤醒。新进程如果被放进一个已经睡下的 CPU 的队列，就要等将近 1 tick，除非别的 CPU 来偷。我们用**空闲轮询**缓解这个问题：空闲 CPU 先轮询一小段时间再睡，与 Linux 虚拟机中 haltpoll 的思路相同。

![图 2  全局就绪队列与每 CPU 就绪队列](figures/fig2-queues.png)

*图 2  全局就绪队列与每 CPU 就绪队列*

**④ 锁顺序与死锁**

课件建议"先拿全局队列锁、后拿进程锁"。我们采用相反的顺序：`p->lock` → 队列锁，并且任何时刻最多持有一把队列锁。xv6 的 `yield()`、`wakeup()`、`fork()` 在把进程置为 `RUNNABLE` 时本来就持有 `p->lock`，顺着这个现状入队，入队点不需要改造。代价是 `pick_next` 摘下进程后要先放掉队列锁，再拿 `p->lock`；在这个间隙里，进程已经不在任何队列中，别的 CPU 选不到它，所以不会被重复运行。全局只有一种锁顺序，并且最多同时持有一把队列锁，不会出现"两个 CPU 各持一把队列锁、互相等待"的环路。

#### （2）每 CPU 多级反馈队列：设计与实现

**① 调度框架与策略**

为了让不同的调度算法共用同一套机制和测试，我们先把 xv6 的调度循环改造成"框架 + 策略"的结构。框架（`kernel/sched_core.c`，约 540 行）负责机制：`scheduler()` 主循环、所有状态转换点（`fork`、`yield`、`sleep`、`wakeup`、`kill`、`exit`）、时钟钩子、记账（运行时间、等待时间、迁移次数等）、事件 trace，以及给测试用的观测系统调用。策略（`kernel/sched_<name>.c`）只实现 `struct sched_policy` 中的一组回调，决定队列怎么组织、下一个运行谁、什么时候让出 CPU。编译时用 `make qemu SCHED=<name>` 选择策略。我们实现了 `orig`（原版行为，作为基线）、`rr`、`prio`、`mlfq`（全局 MLFQ）和 `percpu`（每 CPU MLFQ，即方案 A）5 个策略。

| 回调 | 调用时机 | 调用时持有的锁 |
|---|---|---|
| `enqueue(p, flags)` | `p` 刚变成 `RUNNABLE`；`flags` 区分新建、唤醒、被抢占、主动让出 | `p->lock` |
| `pick_next(cpu)` | 为 `cpu` 选下一个进程并从队列摘下 | 无 |
| `steal(cpu, &victim)` | `pick_next` 返回空时，从别的 CPU 偷取 | 无 |
| `idle(cpu)` | 仍无事可做、即将 `wfi` 之前 | 无（中断关闭） |
| `tick(cur)` | 本 CPU 时钟中断、`cur` 正在运行；返回 1 表示让出 | `cur->lock` |
| `should_preempt(cur, newp)` | `newp` 刚就绪，问是否应抢占正在运行的 `cur` | `newp->lock` |
| `periodic(now)` | CPU0 每 tick 一次（boost） | 无 |

![图 3  调度框架与策略的结构](figures/fig3-framework.png)

*图 3  调度框架与策略的结构*

框架的调度主循环中与策略交互的部分实际填写为：

```c
    stolen = 0;
    p = cur_policy->pick_next(id);
    if (p == 0 && cur_policy->steal) {
      victim = -1;
      p = cur_policy->steal(id, &victim);
      stolen = (p != 0);
    }
    if (p == 0) {
      if (cur_policy->idle && cur_policy->idle(id))
        continue;
      // nothing to run; stop running on this core until an interrupt.
      asm volatile("wfi");
      continue;
    }

    acquire(&p->lock);
    if (p->state != RUNNABLE) {
      // Another cpu got it first (scan-based policies), or a policy bug.
      release(&p->lock);
      continue;
    }
```

拿到 `p->lock` 之后框架再确认一次状态，这样扫描式的 `orig` 策略也能套进同一个框架（它不摘队列，两个 CPU 可能选中同一个进程）。之后框架更新记账（迁移次数、等待时间）、记录 `EV_STEAL`/`EV_RUN` 事件，再 `swtch` 到进程。

**② 每 CPU 队列的数据结构**

```c
struct runqueue {
  struct spinlock lock;                       // 每个 CPU 自己的锁
  struct proc *head[NLEVEL], *tail[NLEVEL];   // 每层一个 FIFO（双向链表）
  uint32 nonempty;                            // 第 k 位 = 第 k 层非空
  int nr;                                     // 排队进程数
} __attribute__((aligned(64)));               // 不同 CPU 的队列不共享缓存行

static struct runqueue rqs[NCPU];
```

进程通过 `p->se.rq_next/rq_prev` 链入所在层，`p->se.level` 是层级，`p->se.slice_left` 是本层剩余配额，`p->se.cpu_hint` 记录它所在的队列。`nonempty` 位图让"找最高非空层"只需几次位运算。`nr` 和 `nonempty` 只在持有本队列锁时写，但允许其他 CPU 无锁读：读到旧值只会让一次决定推迟一个 tick，不影响正确性，偷取和轮询正是靠无锁读来避免到处抢锁。

**③ 单 CPU 内的 MLFQ 规则**

时钟中断时框架调用 `tick`：

```c
static int
percpu_tick(struct proc *cur)
{
  catch_up_boost(cur, __atomic_load_n(&boost_gen, __ATOMIC_RELAXED));

  int best = best_level(load_nonempty(&rqs[cpuid()]));
  int resched = best < cur->se.level; // rule 1, this cpu only

  if (--cur->se.slice_left <= 0) {
    if (cur->se.level < NLEVEL - 1) {
      cur->se.level++;
      sched_trace(EV_DEMOTE, cur, cur->se.level);
      resched = 1; // to the back of the lower queue
    } else if (best <= cur->se.level) {
      resched = 1; // round robin at the lowest level
    }
    cur->se.slice_left = slice(cur->se.level);
  }
  return resched;
}
```

`enqueue` 不重置 `slice_left`，只在换层时重新填满，所以"在配额用完前 1 tick 主动睡眠"的进程照样会沉下去，这是防刷级的关键。boost 用"代数"实现：框架不允许持有队列锁时去拿 `p->lock`，所以 boost 无法直接修改正在运行或睡眠的进程。CPU0 每 `MLFQ_BOOST` tick 把全局 `boost_gen` 加 1，然后依次锁住每个 CPU 的队列，把排队进程移回 level 0；正在运行或睡眠的进程在下一次 `tick` 或入队时（此时持有 `p->lock`）发现自己记录的代数落后，再回到 level 0：

```c
static void
percpu_periodic(uint64 now)
{
  if (MLFQ_BOOST <= 0 || now % MLFQ_BOOST != 0)
    return;

  // Trace the boost before anyone can see the new generation, so that a
  // process that catches up with it (and is then demoted) on another cpu
  // is seen doing so after the EV_BOOST event.
  sched_trace(EV_BOOST, 0, (int)(boost_gen + 1));
  uint64 g = __atomic_add_fetch(&boost_gen, 1, __ATOMIC_RELAXED);
  for (int i = 0; i < NCPU; i++) {
    struct runqueue *rq = &rqs[i];
    rq_lock(&rq->lock);
    // As in "mlfq": level 0 stays in place (re-appending it to itself
    // while walking it would loop forever); the other levels move to the
    // back of level 0, highest first, keeping their order.
    for (struct proc *p = rq->head[0]; p; p = p->se.rq_next)
      catch_up_boost(p, g);
    for (int k = 1; k < NLEVEL; k++) {
      struct proc *p = rq->head[k], *next;
      for (; p; p = next) {
        next = p->se.rq_next;
        q_remove(rq, p);
        catch_up_boost(p, g);
        q_append(rq, p);
      }
    }
    rq_unlock(&rq->lock);
  }
}
```

level 0 原地更新而不是摘下再追加，原因见（4）问题 3。

**④ 多核部分：放置、抢占、偷取与轮询**

`enqueue` 根据进程变为就绪的原因选择队列：新进程放到负载最轻的 CPU（排队数加上正在运行的 1 个，平局时优先本 CPU），一开始就分散负载；被唤醒的进程放回上次运行的 CPU，保持缓存亲和性；被抢占或主动让出的进程留在当前 CPU。用 `cpupin()` 固定了 CPU 的进程（任务一的测试需要）总是放进它固定的 CPU：

```c
static void
percpu_enqueue(struct proc *p, int flags)
{
  int cpu;

  if (p->pincpu)
    cpu = p->pincpu - cpus;
  else if (flags == ENQ_NEW)
    cpu = least_loaded();
  else if (flags == ENQ_WAKEUP)
    cpu = PCPU_AFFINITY && p->acct.last_cpu >= 0 ? p->acct.last_cpu
                                                 : least_loaded();
  else
    cpu = cpuid(); // preempted or yielding: stay here

  struct runqueue *rq = &rqs[cpu];
  rq_lock(&rq->lock);
  if (p->se.on_rq)
    panic("percpu_enqueue: already queued");
  // The allotment is NOT refilled here (rule 4).
  catch_up_boost(p, boost_gen);
  p->se.cpu_hint = cpu;
  p->se.on_rq = 1;
  q_append(rq, p);
  rq_unlock(&rq->lock);
}
```

`should_preempt` 只在新就绪的进程进入的正是 `cur` 所在 CPU 的队列、且层级更高时返回 1。全局 MLFQ 会让任意 CPU 让位，而每 CPU 队列中的进程只会在自己的 CPU 上运行，抢占别的 CPU 没有意义。

偷取分两步。第一步不加锁选受害者：最高非空层最高的 CPU，同层时选排队最多的。第二步只拿受害者一把锁，复查后从它最高非空层的队尾摘下一个进程。偷最高层，满足"偷取高优先级进程"的要求；偷队尾，因为它在那一层中最晚排队、离在受害者上运行最远，偷走对受害者影响最小。空闲 CPU 上唯一的排队进程也可以偷：那个 CPU 可能正睡在 `wfi` 里，要等下一个 tick 才运行它，小偷现在就能运行它（这条规则是排查（4）问题 1 后加的）。任务一的 `cpupin()` 加入后，偷取还要跳过被固定的进程：

```c
static struct proc *
percpu_steal(int thief, int *victim)
{
  int v = -1, vlevel = NLEVEL, vnr = 0;
  struct proc *p = 0;

  if (!PCPU_STEAL)
    return 0;

  // Choose a victim without taking any lock.
  for (int i = 0; i < ncpu(); i++) {
    if (i == thief)
      continue;
    struct runqueue *rq = &rqs[i];
    int n = load_nr(rq);
    if (n == 0)
      continue;
    int k = best_level(load_nonempty(rq));
    if (k < vlevel || (k == vlevel && n > vnr)) {
      v = i;
      vlevel = k;
      vnr = n;
    }
  }
  if (v < 0)
    return 0;

  // Hold only the victim's lock, and check again.
  struct runqueue *rq = &rqs[v];
  rq_lock(&rq->lock);
  // Take the tail of the highest non-empty level, skipping processes
  // pinned with cpupin() (they must stay on their cpu); if a whole level
  // is pinned, try the next one. pincpu is only written by the process
  // itself before it is queued, so reading it under the queue lock is safe.
  for (int k = best_level(rq->nonempty); k < NLEVEL && !p; k++) {
    if (!(rq->nonempty & (1u << k)))
      continue;
    struct proc *cand = rq->tail[k];
    while (cand && cand->pincpu)
      cand = cand->se.rq_prev;
    if (cand) {
      p = cand;
      q_remove(rq, p);
      p->se.on_rq = 0;
      *victim = v;
    }
  }
  rq_unlock(&rq->lock);
  return p;
}
```

空闲轮询在 `idle` 回调中：空闲 CPU 在 `wfi` 之前用 `PCPU_POLL` 个时钟周期（默认 0.1 tick）无锁地查看各队列的 `nr`，发现有排队进程就回到调度循环，超时才睡下：

```c
static int
percpu_idle(int cpu)
{
  if (PCPU_POLL <= 0)
    return 0;
  uint64 end = r_time() + PCPU_POLL;
  int found = 0;
  intr_on();
  while (!found && r_time() < end) {
    for (int i = 0; i < ncpu() && !found; i++)
      if ((i == cpu || PCPU_STEAL) && load_nr(&rqs[i]) > 0)
        found = 1;
  }
  intr_off();
  return found;
}
```

**⑤ 加锁设计与可调参数**

| 操作 | 持有的锁 | 说明 |
|---|---|---|
| `enqueue`/`dequeue` | `p->lock` → 目标队列锁 | 只拿一把队列锁 |
| `pick_next` | 本 CPU 队列锁 | 先无锁看 `nr`，为 0 直接返回，避免空闲 CPU 反复抢锁 |
| `steal` | 受害者队列锁 | 先无锁选择，再只拿一把锁复查 |
| boost | 逐个拿每个 CPU 的队列锁 | 不同时持有两把 |
| `tick` | `cur->lock` | 只无锁读本 CPU 的 `nonempty` |
| `idle` | 无 | 只做无锁读 |

| 参数 | 默认值 | 含义 |
|---|---|---|
| `MLFQ_LEVELS` | 4 | 每个 CPU 的层数（要求 3–4） |
| `MLFQ_SLICE0` | 1 | level 0 的配额，第 k 层为 `MLFQ_SLICE0 << k`（1/2/4/8 tick） |
| `MLFQ_BOOST` | 50 | boost 周期（tick），0 表示不 boost |
| `PCPU_STEAL` | 1 | 0 表示关闭偷取（对照实验） |
| `PCPU_AFFINITY` | 1 | 0 表示唤醒时放到负载最轻的 CPU（对照实验） |
| `PCPU_POLL` | `TICK_INTERVAL/10` | 空闲轮询的时钟周期数，0 表示不轮询（对照实验） |

所有参数都通过 `getschedparams` 系统调用导出，测试据此计算预期值，不写死参数。

#### （3）调度测试及结果

**① 测试设计原则**

调度测试最容易写成"看 printf 是否交替出现"，这种测试在 QEMU 上很不稳定，而且只能看出"有没有轮转"。我们的测试只通过观测接口看系统：`getpinfo` 给出每个进程的状态、层级、运行/等待 tick 和迁移次数，`getschedstat` 给出每个 CPU 的选择次数、偷取次数和队列锁自旋次数，`schedtrace` 给出内核记录的调度事件（RUN、PREEMPT、SLEEP、WAKE、STEAL、DEMOTE、BOOST 等）。测试不读策略的数据结构，同一套测试可以评判任何写法的实现。判定以内核 tick 和 trace 为准，不用墙上时间；trace 中每个事件都带 `time` CSR 时间戳（10 MHz），可以精确到微秒。测试按事件顺序重放 trace，跟踪每个进程的状态、层级和所在队列，再检查调度规则，例如"每次偷取都拿了受害者最高层的进程"。层数、配额、boost 周期都从 `getschedparams` 读出再计算预期，评分时还会用非默认参数（3 层、配额 2/4/8、boost 40）再跑一遍。xv6 没有 IPI，多核判据都允许 1 tick 的延迟。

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
| `mlfq_new_top` | 新进程从 level 0 开始，从创建到运行 < 0.5 tick | 2 |
| `mlfq_demote` | CPU 密集进程依次降到 1, 2, …, 最底层，相邻两次降级恰好相隔该层配额 | 2、3 |
| `mlfq_bottom_rr` | 最底层的进程每次运行恰好一个底层配额，轮流运行 | 2 |
| `mlfq_io_stay` | 计算进程都在下层时，I/O 进程每次被唤醒都在 0.5 tick 内运行；I/O 进程从不沉到最底层 | 规则 1 |
| `mlfq_boost` | 相邻两次 boost 恰好相隔 `boost_interval`；boost 后沉底的进程回到 level 0 | 3 |
| `mlfq_gaming` | 每次在配额用完前 1 tick 主动睡眠的进程仍然沉到最底层 | 防刷级 |

多核测试（`smptest`）：

| 测试 | 判据 | 对应要求 |
|---|---|---|
| `smp_balance` | 2×ncpu 个计算进程：总耗时 ≤ 理想值 ×1.3 + 3 tick；每个 CPU 利用率 ≥ 70%；fork 时就分散到各 CPU | 1、4 |
| `smp_steal` | 长短不一的进程：每个进程等待期间"有 CPU 空闲"的时间 ≤ 2 tick（工作守恒）；发生了偷取；偷取拿的是最高层 | 4 |
| `smp_steal_prio` | 人为构造受害者队列中高低层混杂的场景，检查每次偷取都拿最高层的进程 | 4 |
| `smp_affinity` | 唤醒后的运行全部在上次运行的 CPU 上，除非中间被偷；迁移次数 ≤ 运行次数的 30% | 5 |
| `smp_local_preempt` | 唤醒的 I/O 进程在本 CPU 的下一个 tick 抢占低层的计算进程；其他 CPU 上的进程不被无谓抢占 | 2（多核下的规则 1） |
| `smp_boost` | boost 后每个 CPU 上的进程都回到 level 0 | 3 |
| `smp_forkwait` | 100 轮 fork/exit/wait 在 20 tick 内完成；空闲 CPU 睡下后，新进程也能马上运行 | 4（回归测试） |
| `smp_idle_poll` | 唤醒到刚空闲的 CPU 上的进程，平均等待 ≤ 忙等时长的 1/4 | 空闲轮询（回归测试） |
| `smp_contention` | 记录选择次数、偷取次数、队列锁自旋次数（只记录数据） | 1 |
| `smp_stress` | 2×ncpu 个 worker 跑 6 秒：fork/exit、睡眠、管道、kill 混合；无 panic、无死锁、无丢进程 | 1 |

**③ 测试结果**

> 【截图 2-1】`make qemu SCHED=percpu CPUS=3`，在 xv6 中运行 `schedinfo`。应能看到 `policy=percpu ncpu=3`，`mlfq: levels=4 boost_interval=50 slices=1 2 4 8`，`percpu: steal=1 wake_affine=1 idle_poll=100000`，以及每个 CPU 的 `steals`、`rq_spins` 统计。

> 【截图 2-2】`make qemu SCHED=percpu CPUS=1`，运行 `mlfqtest`。应能看到 6 个 `test mlfq_xxx: OK`。

> 【截图 2-3】`make qemu SCHED=percpu CPUS=3`，运行 `smptest`。每个测试都会打印测得的数据，例如：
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

> 【截图 2-4】宿主机上运行 `./grade-lab-sched -p percpu`。应能看到 7 个套件的每个测试都是 `OK`，最后 `Score: 69/69`。

| 项目 | 结果 |
|---|---|
| 方案 A（`percpu`）评分 | 69/69 |
| 全部 5 个策略评分 | 218/218 |
| `usertests` | 5 个策略在 `CPUS=1` 和 `CPUS=3` 下均为 `ALL TESTS PASSED` |
| CI（GitHub Actions） | 每次提交自动运行上述测试，均通过 |

关掉某个机制后，对应的测试会失败，说明测试确实在检验这个机制：

> 【截图 2-5】`make qemu SCHED=percpu CPUS=3 PCPU_STEAL=0`，运行 `smptest smp_steal`。应看到：
>
> ```
> smp_steal: 0 steals; waiting while a cpu was idle: longest 1.0, total 14.8 ticks
> test smp_steal: FAIL: no process was stolen [user/smptest.c:440]
> ```
>
> FAIL 行后面会自动打印这段时间的各 CPU 时间线：cpu2 在第 20 tick 左右就空了（一串 `.`），而 cpu0 上的进程还在轮流运行到第 35 tick。截图要包含这段时间线。

> 【截图 2-6】`make qemu SCHED=percpu CPUS=3 PCPU_AFFINITY=0`，运行 `smptest smp_affinity`。应看到：
>
> ```
> smp_affinity: 8 of 46 wakeups ran on the same cpu; 38 migrations in 49 runs
> test smp_affinity: FAIL: 38 woken processes ran on another cpu without being stolen ...
> ```
>
> 与【截图 2-3】中默认配置的 `47 of 47 wakeups ran on the same cpu; 0 migrations` 对照。

> 【截图 2-7】空闲轮询的效果。分别在 `make qemu SCHED=percpu CPUS=3` 和 `make qemu SCHED=percpu CPUS=3 PCPU_POLL=0` 下各运行 3 次 `schedviz -s mixed`，对比每行 `SUMMARY` 中的 `span`（总耗时）和 `wait`（平均等待）。实测默认配置 `span=10.0–10.4`、`wait=0.3–0.5`，不轮询时 `span=11.5–13.5`、`wait=0.8–1.9`。

**④ 测试本身的有效性**

测试通过不等于实现正确，测试可能太宽松。为了检验测试，我们故意制造了 12 个有 bug 的 `percpu` 变体（变异测试），看测试能否把它们抓出来：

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

12 个变体中有 11 个被稳定抓到。剩下的"`tick` 看错队列"几乎等价于正确实现：唤醒时框架已经对所有 CPU 检查过抢占，`tick` 里的检查只是后备。单核 MLFQ 的 10 个变体（可刷级、新进程放在底层、不降级、boost 死循环等）全部被 `mlfqtest` 抓到。

变异测试只能说明测试能抓到错误，不能说明写法不同的正确实现也能通过。为此我们又用与参考实现不同的数据结构重写了一遍 4 个策略，例如每 CPU 一条链表、偷"排队最多的 CPU 的最高层第一个"。这一遍发现了测试和讲义各一处问题，见（4）问题 6。

**⑤ 对比实验**

我们用 `tools/sched-compare` 在同样的负载下比较 5 个策略，每组运行 5 次取平均。`cpu` 负载为 CPU 数 + 2 个计算进程；`io` 负载为同样个数的进程，循环"少量计算 + 睡 1 tick"；`mixed` 负载为 2 个计算 + 2 个 I/O；`forkburst` 负载为一次 fork 12 个各 1 tick 的短进程。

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

`percpu` 分别关掉一个机制（`CPUS=3`）：

| 负载 | 配置 | 总耗时 | 利用率 | 平均等待 | 迁移 | 锁自旋 |
|---|---|---|---|---|---|---|
| cpu | 默认 | 17.3 | 95% | 4.7 | 2 | 123 |
| | 关闭偷取 | 20.5 | 80% | 7.6 | 0 | 0 |
| io | 默认 | 9.5 | — | 0.0 | 13 | 1701 |
| | 关闭亲和性 | 9.5 | — | 0.0 | 26 | 1648 |
| | 关闭轮询 | 9.6 | — | 0.1 | 16 | 247 |
| mixed | 默认 | 10.5 | 62% | 0.3 | 3 | 557 |
| | 关闭轮询 | 12.8 | 51% | 1.6 | 5 | 9 |

> 【截图 2-8】分别在 `make qemu SCHED=orig CPUS=3` 和 `make qemu SCHED=percpu CPUS=3` 下运行 `schedviz cpu`，左右并排截图。时间线上，`orig` 的每个 CPU 每个 tick 都换进程（字母不断变化），进程表的 `migr` 列每个进程约 10 次；`percpu` 的每个 CPU 长时间运行同一个进程，`migr` 列为 0 或 1，CPU 表中可以看到少量 `steals`。

> 【截图 2-9】单核下 MLFQ 与 RR 的对比。分别在 `make qemu SCHED=rr CPUS=1` 和 `make qemu SCHED=percpu CPUS=1` 下运行 `schedviz mixed`，上下并排截图。RR 的时间线是 `AACCAACC…`，最后一段 `......` 是两个计算进程跑完后只剩 I/O 进程、CPU 空转，进程表中 I/O 进程（`io` 行）的 `wait` 约 15 tick；percpu 的时间线没有空转，I/O 进程的 `wait` 只有 0.4–1.4 tick，总时长从约 25 tick 缩短到约 19 tick。

![图 4  3 核计算负载下各策略的迁移次数与平均等待](figures/fig4-migrations.png)

*图 4  3 核计算负载下各策略的迁移次数与平均等待*

![图 5  percpu 分别关掉偷取、亲和性、空闲轮询的影响](figures/fig5-ablation.png)

*图 5  percpu 分别关掉偷取、亲和性、空闲轮询的影响*

单核 `mixed` 负载下，I/O 进程醒来就能抢占沉到下层的计算进程，与 RR 相比平均等待从 12.6 降到 4.8 tick，总耗时从 25.8 降到 19.8 tick。MLFQ 的代价落在短作业上：level 0 只有 1 tick 配额，略长于配额的短作业会被拆开，`forkburst` 的平均等待是 RR 的两倍。

多核 `cpu` 负载下，每 CPU 队列把迁移次数从全局 MLFQ 的 15 次降到 2 次，平均等待也最低。偷取保证了负载均衡：5 个进程分到 3 个 CPU 上必然是 2/2/1，不偷取时那个 CPU 跑完唯一的进程后就空闲，利用率从 95% 降到 80%，总耗时增加 18%。空闲轮询弥补了没有 IPI 的问题，关掉轮询后 `mixed` 负载总耗时增加 22%。

锁竞争的结果是双面的。大家都忙时（`cpu` 负载），每 CPU 队列的锁自旋（123）远低于全局队列（811）；大家都闲时（`io` 负载），几个正在轮询的空闲 CPU 会同时去偷同一个刚被唤醒的进程，自旋反而更多，关掉轮询后从 1701 降到 247。QEMU 中迁移没有真实的缓存代价，所以亲和性的收益在这里只体现为迁移次数，体现不到运行时间上；锁自旋次数受宿主机线程交错影响，噪声很大，只能看数量级。

#### （4）调度异常结果与排查分析

**问题 1：`usertests` 在 3 核下超时**

`smptest` 全部通过，但 `usertests` 在 `CPUS=3` 下 10 分钟都跑不完，卡在 `twochildren`（1000 轮"fork 两个子进程再等待"）。用 `Ctrl-p` 打印进程表，有一个 `RUNNABLE` 进程排在某个 CPU 的队列里，三个 CPU 却都在 `scheduler` 里；用 QEMU monitor 的 `info registers` 看 PC，三个 CPU 都停在 `wfi` 上。临时加的队列一致性检查排除了链表损坏；隔几秒再按一次 `Ctrl-p`，进度在走，只是很慢，说明不是死锁，而是每一轮都在等。

原因在第一版的偷取规则：它不偷"空闲 CPU 上唯一的排队进程"，理由是"它马上就会自己运行"。但 xv6 没有 IPI，那个空闲 CPU 正睡在 `wfi` 里，要等它自己的下一个时钟中断（约 100 ms），而 fork 恰好把子进程放在负载最轻的 CPU，也就是这个空闲 CPU，于是每一轮 fork 都要白等一两个 tick。我们改为任何排队进程都可以被偷，修改后 `twochildren` 8 秒通过，并新增回归测试 `smp_forkwait`：100 轮 fork/exit/wait 必须在 20 tick 内完成（修复前 103 tick，修复后约 4–6 tick）。

**问题 2：`usertests` 的 `reparent2` 在 3 核下偶发 "fork failed"**

问题 1 修好后，`reparent2` 约有 2/7 的概率失败。它循环 800 次制造孤儿进程，交给 init 回收。在 `allocproc` 失败时临时打印进程表，64 项中约 55 个是 `ZOMBIE`，都在等 init 回收；init 自己是 `RUNNABLE`，已经降到 level 1–3，因为回收大进程映像本身需要不少 CPU。对照实验中，全局队列的 `mlfq` 4/4 通过，`percpu` 约 2/7 失败；让 init 永不降级后，`percpu` 6/6 通过，说明问题出在"降了级的 init 等不到 CPU"。抓 trace 看到，CPU0 几乎整段时间都空闲、睡在 `wfi` 里，而 init 每次被唤醒都排在一个忙碌 CPU 的队列里，要等约 1 ms，直到那个 CPU 跑完手上的进程、进入调度循环时把它偷走；全局队列下，任何一个刚空出来的 CPU 都能马上取到 init。

我们先后试过改偷队头（无改善）、唤醒时若上次的 CPU 空闲就放到唤醒者的 CPU（4/5 通过）、上次的 CPU 有更高层进程时改放最空闲的 CPU（1/6，更糟）。最终加入空闲轮询，让刚空闲的 CPU 先轮询 0.1 tick 再睡，之后 `reparent2` 单独跑 6/6、完整 `usertests` 连续通过。为此新增回归测试 `smp_idle_poll`：有轮询时被唤醒的进程平均约 20 µs 就开始运行，没有轮询时要 3.5–5.5 ms。

![图 6  reparent2 问题：修复前后的调度时间线（示意）](figures/fig6-reparent2.png)

*图 6  reparent2 问题：修复前后的调度时间线（示意）*

**问题 3：MLFQ 的 boost 让整个内核挂死**

这个问题在全局 MLFQ 阶段发现，`percpu` 沿用了修复。某个有 bug 的变体（所有进程都不降级）运行时，整个系统没有任何响应，连 `Ctrl-p` 都没反应。我们用 QEMU monitor（`Ctrl-a c`，`info registers`）取出各 CPU 的 PC，再用 `riscv64-linux-gnu-addr2line -e kernel/kernel <PC>` 定位到 boost 函数中的循环。第一版 boost 把每一层（包括 level 0）的进程摘下，再追加到 level 0 队尾。遍历 level 0 时，只要有两个以上的进程就会无限循环：A 被追加到 B 之后，B 的 `next` 又指向 A。这段代码在时钟中断里运行，持有队列锁、关着中断，所以整个内核挂死。正确的策略只有在 boost 的那一刻 level 0 有两个以上排队进程时才会触发，第一版的 6 个测试都没覆盖到。我们改为 level 0 的进程原地更新，只移动其他层；在 `mlfq_boost` 测试中加入 3 个每 tick 都醒来的 I/O 进程，保证 boost 时 level 0 有多个排队进程。旧代码作为变体保留，新测试能稳定抓到它。

**问题 4：trace 记录顺序导致测试误报**

`smp_steal_prio` 偶发报告"偷取拿了低层进程"，而且在几个与偷取无关的变体上也出现过。原因是唤醒事件 EV_WAKE 在进程入队之前记录，偷取事件 EV_STEAL 在偷到之后记录。如果唤醒者正在等受害者的队列锁，小偷先拿到锁、偷走了一个低层进程，trace 里那个高层进程看起来"已经在受害者队列里了"，实际上它还没入队。宿主机挂起持锁的 vCPU 线程时，这个窗口可以长达几毫秒。我们在回放时不计偷取前 50 µs 内才变为 `RUNNABLE` 的进程，判据从"每次都必须取最高层"改为"取错的次数 ×4 ≤ 混杂偷取次数"；"偷最底层"的变体在每次混杂偷取时都会取错（实测 9/9），仍然能被抓到。boost 和降级的顺序有同一类问题：原来先让新的 boost 代数可见、后记录 EV_BOOST，另一个 CPU 上的进程可能在这之间降级，于是它的 DEMOTE 出现在 BOOST 之前，`smp_boost` 偶发误报。我们改为先记录 EV_BOOST，再让新的代数可见。

**问题 5：`smp_idle_poll` 结果呈双峰，偶发失败**

完整评分中 `smp_idle_poll` 偶发失败一次（平均 1572 µs，阈值 1250 µs）。重复运行发现，通常约 20 µs，但约 1/15 的运行中有几轮等满 5 ms。测试的前提"子进程被唤醒到一个空闲 CPU 上"不总成立：宿主机的调度抖动可能让子进程跑到测试进程所在的 CPU 上，此后唤醒亲和性每次都把它送回这个忙碌的 CPU，而其他 CPU 已经空闲超过轮询窗口、睡下了。我们让测试每轮用 `getpinfo` 检查前提，只评判前提成立的轮次，凑够 28 轮为止（最多 100 轮）。修改后 35 次运行全部通过（其中 15 次宿主机加压），不轮询的变体仍然被抓到。

**问题 6：测试本身会放过 bug，或对正确实现过严**

变异测试发现了两处过松的测试。亲和性测试中，`pause()` 的睡眠者每个 tick 都被 CPU0 按进程表顺序一起唤醒，"唤醒放到最空闲的 CPU"的错误实现恰好每次都把同一个进程放回同一个 CPU；我们改为由测试进程逐个写管道唤醒，并要求"唤醒后在别的 CPU 运行，必须有对应的 EV_STEAL"。偷取顺序方面，自然负载下偷取会在 1 tick 内消除不平衡，受害者队列里很少同时有高低层进程，"偷最底层"的错误实现查不出来，于是新增 `smp_steal_prio`，人为制造这种场景。

第二套实现发现了两处过严的地方。`mlfq_io_stay` 中，I/O 进程被唤醒后、运行之前恰好发生 boost，计算进程回到 level 0 并排在它前面；MLFQ 的规则没有规定 boost 后的排队顺序，所以改为不评判这种唤醒。讲义漏写了一条规则：最底层配额用完时，第二套实现总是让出 CPU，即使没有别的进程在等，于是被 `smp_local_preempt` 判为"无谓的抢占"。这在 trace 上与测试要抓的跨 CPU 抢占无法区分，所以测试不放宽，而是在讲义中写明"有同层或更高层在等才让出"。

**局限**

xv6 没有 IPI：唤醒落在忙碌 CPU 上时，抢占要等那个 CPU 的下一个 tick；落在已经睡下的 CPU 上时，只能靠别的 CPU 偷取。空闲轮询只覆盖刚空闲的 CPU，代价是每次空闲最多空转 0.1 tick。多个轮询中的 CPU 会同时去偷同一个进程，可以像 Linux 的 nohz 空闲均衡那样，指定一个 CPU 代替所有空闲 CPU 做均衡。调度按 tick 记账，总在 tick 到来之前就睡下的进程不会被记账，可以借此留在高层；更精确的做法是在开始和停止运行时读 `time` CSR，按微秒记账。偷取只在本地队列全空时发生，没有周期性的主动均衡。

---

## 参考文献

[1] Russ Cox, Frans Kaashoek, Robert Morris. xv6: a simple, Unix-like teaching operating system (RISC-V version)[M/OL]. MIT PDOS. https://pdos.csail.mit.edu/6.1810/

[2] MIT 6.1810 Operating System Engineering, Fall 2026. Lab: system calls; Lab: page tables; Lab: traps; Lab: Copy-on-Write Fork; Lab: locks; Lab: file system[EB/OL]. https://pdos.csail.mit.edu/6.1810/

[3] Remzi H. Arpaci-Dusseau, Andrea C. Arpaci-Dusseau. Operating Systems: Three Easy Pieces[M/OL]. Arpaci-Dusseau Books: 第 8 章 Scheduling: The Multi-Level Feedback Queue；第 10 章 Multiprocessor Scheduling；第 31 章 Semaphores（读写锁）.

[4] RISC-V International. The RISC-V Instruction Set Manual, Volume II: Privileged Architecture[S]. 第 10 章 Supervisor-Level ISA（Sv39）.

[5] Robert D. Blumofe, Charles E. Leiserson. Scheduling multithreaded computations by work stealing[J]. Journal of the ACM, 1999, 46(5): 720-748.

[6] The Linux Kernel Documentation. CFS Scheduler; Scheduler Domains; Guest halt polling[EB/OL]. https://docs.kernel.org/

[7] 武汉大学国家网络安全学院.《操作系统设计与实践》实验八：进程调度；实验十：期末综合实验[Z]. 2026.
