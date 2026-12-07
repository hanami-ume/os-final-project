# AGENT.md：期末任务一（集成完整 OS）工作指南

本文件写给在本地执行整合的 agent，也写给组员。任务：在 `integrate` 分支上，把各次 lab 已经完成的功能移植到本仓库，形成课件"任务 1：集成前面的各次任务，形成一个完整的 OS"要求的系统。全部完成并通过回归后，再通过 PR 合入 `main`。

- 课件要求：OS Lab 10（期末任务）任务 1，原文见下面的"完成清单"。
- 本仓库已经完成任务 2（方案 A，每 CPU MLFQ），见 [`doc/lab10-task2.md`](doc/lab10-task2.md)。**整合不能破坏调度部分。**
- 截止：第 15 周星期四（验收面试 + 报告 + 代码）。

---

## 0. 基本规则

1. **只在 `integrate` 分支（或从它分出的功能分支）上工作**，不要直接提交到 `main`，不要 force push 别人的分支。
2. **一个功能一个提交**（或一个小分支 → 合回 `integrate`）。提交说明写清"来源 lab 目录 + 原提交/文件 + 做了哪些适配"。
3. **移植，而不是合并**：本地 lab 代码和本仓库的 git 历史无关，上游 xv6 的版本也可能不同。不要用 `git merge` 或整文件覆盖。做法是：取出 lab 相对于它自己基线的 diff，读懂，再在本仓库对应位置手工落地。
4. **没有找到来源就停下来问人**，不要自己从零编一个实现冒充"已完成的 lab"。如果组里确实没做过某一项，在 `doc/integrate/sources.md` 里标"需新写"，并先问清由谁来写。
5. 每完成一项都跑第 6 节的回归。调度测试（`./grade-lab-sched`）失败时，先修好再继续。
6. 代码风格：CI 会运行 `make fmt && git diff --exit-code`（clang-format）。提交前运行 `make fmt`。需要 clang-format 19 及以上（18 不认识 `.clang-format` 里的 `BreakAfterReturnType`）：`sudo apt-get install -y clang-format-20 && sudo ln -sf /usr/bin/clang-format-20 /usr/local/bin/clang-format`。
7. 不要提交构建产物（`*.o`、`fs.img`、`kernel/kernel` 等，`.gitignore` 已覆盖）。也不要提交 lab 目录里的个人文件，例如 `time.txt`、`answers-*.txt`。

## 1. 本地目录

```
/mnt/e/Lab/2026Fall/os/
  lab1 … lab9          各次 lab 的代码（来源）
  xv6-labs-2026        MIT 6.1810 2026 的 lab 仓库（可能各 lab 在不同分支）
  final-lab            期末相关（先看里面有什么，可能已有部分工作）
  ARCHIVE  lect  xv6-riscv-book
```

建议把本仓库 clone 到旁边，例如 `/mnt/e/Lab/2026Fall/os/os-final-project`：

```bash
git clone git@github.com:hanami-ume/os-final-project.git
cd os-final-project && git checkout integrate
```

注意：WSL 下在 `/mnt/e`（Windows 盘）上编译很慢，`fs.img` 也会变大。可以 clone 到 Linux 侧（例如 `~/os-final-project`），用绝对路径读取 `/mnt/e/...` 下的 lab 代码。

## 2. 第一步：盘点来源（先做这个，写成文档）

在动代码之前，先逐个检查 `lab1`…`lab9`、`xv6-labs-2026`、`final-lab`，把结果写进 `doc/integrate/sources.md` 并提交。每个目录要弄清：

- 它是不是 git 仓库：`git -C <dir> log --oneline -20`、`git -C <dir> branch -a`。如果是 MIT lab 仓库，功能通常在 `util / syscall / pgtbl / traps / cow / lock / fs / mmap / net` 等分支上。
- 它的基线：找到"导入/起始"提交，用 `git diff <基线>..<分支> --stat` 列出改过的文件。不是 git 仓库时，与 `xv6-labs-2026` 对应分支或上游 xv6 做 `diff -ruN` 对比。
- 它实现了下表的哪一项，测试程序叫什么，评分脚本（`grade-lab-*`）在不在、能不能通过。
- 它基于的 xv6 版本命名（见第 3 节）。

`sources.md` 的格式：

| 功能 | 来源目录 / 分支 | 关键文件 | 测试程序 | 原来是否通过 | 备注 |
|---|---|---|---|---|---|
| trace | lab2 (syscall 分支) | kernel/syscall.c, sysproc.c, user/trace.c | trace | ✅ grade 满分 | |

同一功能有多个版本时（不同组员各做了一份），选测试最完整、改动最小的那一份，并在备注中说明理由。

## 3. 本仓库与 lab 代码的差异（移植时必须适配）

本仓库基于上游 `mit-pdos/xv6-riscv` @ `fa2ddcb7`（2026-11-05），比很多 lab 的基线更新，命名可能不同。**先 grep 确认，不要假设**：

| 本仓库 | lab 代码里可能叫 |
|---|---|
| `printk()`（`kernel/printk.c`） | `printf()`（`kernel/printf.c`） |
| `kfork()` / `kexit()` / `kwait()` / `kkill()` | `fork()` / `exit()` / `wait()` / `kill()` |
| 系统调用 `pause`（`sys_pause`） | `sleep`（`sys_sleep`） |
| `uvmalloc`/`uvmcopy`/`walk` 等签名 | 用 `kernel/defs.h` 核对参数个数 |

调度框架已经改过的地方（**这些位置最容易冲突**）：

| 文件 | 调度框架的改动 | 移植时注意 |
|---|---|---|
| `kernel/trap.c` | 时钟中断不再直接调 `yield()`，而是调 `sched_clock()`（usertrap 与 kerneltrap 都是）；`clockintr()` 中加了 `sched_periodic(ticks)`；时钟间隔用 `TICK_INTERVAL` | alarm 的计数放在 usertrap 的 `which_dev == 2` 分支里、`sched_clock()` **之前**；COW、懒分配等缺页处理（`r_scause() == 12/13/15`）加在 `syscall` 分支之后的 `else if` 链中；不要恢复成 `yield()` |
| `kernel/proc.c` | `scheduler()` 移到 `kernel/sched_core.c`；`p->state = RUNNABLE` 都改为 `sched_make_runnable(p, ENQ_*)`；`allocproc` 中调 `sched_proc_init` | lab 里任何把进程置为 RUNNABLE 的代码，都要改用 `sched_make_runnable`，否则进程不会进入就绪队列（表现为卡死）。ugetpid 的 USYSCALL 页、alarm 字段在 `allocproc`/`freeproc`/`proc_pagetable`/`proc_freepagetable` 中添加，与 `sched_proc_init` 互不干扰 |
| `kernel/proc.h` | `struct cpu` 增加 `need_resched`、`stat`；`struct proc` 末尾增加 `se`、`acct` | 新字段加在已有字段之后，不要删改调度字段 |
| `kernel/spinlock.c/.h` | 增加 `acquire_count()`、`tryacquire()` | lock lab 若给 `struct spinlock` 加了统计字段（`n`、`nts`）并改了 `acquire()`，要把统计同样加进 `acquire_count()`/`tryacquire()` |
| `kernel/syscall.h/.c`、`user/usys.pl`、`user/user.h` | 系统调用 23–29 已被调度占用 | **新系统调用从 30 开始编号**，见第 5 节 |
| `kernel/param.h` | `FSSIZE` 改为 4000 | bigfile 需要更大的 `FSSIZE`（见 4.5） |
| `Makefile` | `SCHED=`、调度参数、`SCHEDLIB_PROGS`、`make grade` | 只在 `UPROGS` 和 `OBJS` 中追加；新增的内核 `.c` 加到 `OBJS`（`sched_*.c` 由通配符自动加入）。已有 `-fno-omit-frame-pointer`，backtrace 可直接用 |
| `kernel/main.c` | `sched_init()`、`sched_cpu_online()` | 新的初始化调用（例如 per-CPU `kinit`）不要放到 `sched_init()` 之后才需要的位置；保持 `scheduler()` 在最后 |

调度框架的接口与加锁约定见 [`doc/sched-api.md`](doc/sched-api.md)。改 `proc.c`、`trap.c` 之前先读 §3（锁顺序：`p->lock` → 队列锁）。

## 4. 整合顺序与每项要点

按依赖关系排序：先做改动小、风险低的项，再做内存（COW、superpage、per-CPU kalloc 互相影响），最后做文件系统（会改磁盘格式）。每一项都要：移植代码 → 加入测试程序 → 回归 → 提交。

### 4.1 系统调用增强（syscall lab）

- **trace**：`struct proc` 加 `tracemask`，fork 时继承；`syscall()` 在返回后按掩码打印 `pid: syscall name -> ret`。系统调用名字表要覆盖本仓库的全部调用，包括 23–29 的调度调用和之后新增的调用。
- **sysinfo**：空闲内存与进程数。空闲内存的统计要在 per-CPU kalloc（4.4）之后改为"遍历所有 CPU 的空闲链表"。进程数可能要排除 UNUSED 状态。
- **sandbox**（含路径白名单）：按来源 lab 的语义移植，通常是系统调用掩码加路径白名单。拦截点放在 `syscall()` 分发前（掩码）和 `sys_open`/`sys_exec` 等取路径处（白名单）。symlink（4.5）完成后，要确认白名单检查的是**解析后的路径**，否则可以用软链接绕过白名单。在 `sources.md` 中写明白名单的匹配规则。

### 4.2 Trap 与调试（traps lab）

- **backtrace**：`r_fp()` 加入 `riscv.h`；`backtrace()` 沿帧指针回溯，到页边界为止；**在 `panic()` 中调用**（课件要求"挂载到 panic"）。`panic` 在 `printk.c` 里。
- **alarm**（`sigalarm`/`sigreturn`）：`struct proc` 加 interval、计数、handler、保存的 trapframe 副本（`kalloc` 一页，在 `freeproc` 中释放）、"正在处理"标志。计数在 usertrap 时钟分支中、`sched_clock()` 之前完成。`sigreturn` 返回 `a0` 原值。
- 验证：`alarmtest`、`bttest`。另外人为触发一次 panic 看回溯输出，截图留给报告。

### 4.3 页表与高级内存（pgtbl lab）

- **vmprint**：按 lab 的接口实现（系统调用或在 exec 中打印）。不要在默认启动时打印大量输出，否则会干扰 `test-xv6.py` 和 `grade-lab-sched` 的输出匹配。如果 lab 要求在 exec init 时打印，用编译开关或系统调用控制。
- **pgaccess**：`PTE_A` 定义加入 `riscv.h`，查询后清除 A 位。
- **ugetpid（USYSCALL）**：`memlayout.h` 加 `USYSCALL (TRAPFRAME - PGSIZE)`；`proc_pagetable` 映射只读 `PTE_R|PTE_U`，`proc_freepagetable` 解除映射，`freeproc` 释放该页。确认 `KSTACK` 和其他固定映射不与它重叠。
- **superpages**：通常需要在 `kalloc.c` 预留一块 2MB 对齐的超级页池，并在 `uvmalloc`/`uvmdealloc`/`uvmunmap`/`uvmcopy`/`walk` 中支持 level-1 叶子 PTE。和 COW、per-CPU kalloc 都会冲突，见下面两项。

### 4.4 COW 与 per-CPU kalloc（cow lab、lock lab）

建议顺序：**per-CPU kalloc → COW → 再把 superpage 和二者对齐**。

- **per-CPU kalloc + 偷取**：`kmem[NCPU]`，每个有自己的锁。`kalloc`/`kfree` 中取 `cpuid()` 前后要 `push_off()`/`pop_off()`。本地链表为空时，从其他 CPU 偷取（一次偷一批），**同一时刻最多持有一把 kmem 锁**，避免死锁。`kinit` 中把所有空闲页给当前 CPU，或者平均分配。
- **COW fork**：`PTE_COW`（用 RSW 位）；`uvmcopy` 只映射不拷贝，清 W 位、置 COW 位；物理页引用计数数组（按 `(pa - KERNBASE) / PGSIZE` 下标）加锁；`usertrap` 在 scause 15（store page fault）时复制；`copyout` 也要处理 COW 页。`kfree` 在引用计数降到 0 时才真正释放。
  - 引用计数与 per-CPU kalloc：引用计数是全局数组，有自己的锁（或用原子操作），不放在 per-CPU 结构里。
  - superpage 与 COW：fork 超级页时，要么在 COW 时整块复制 2MB，要么拆成 4KB 页再走 COW。二选一，写进 `sources.md`。超级页池的页不进 per-CPU 空闲链表。
- **lock lab 的统计**：`kalloctest` 依赖 lock lab 的锁统计（`statistics` 设备/文件、`spinlock` 中的计数）。如果来源 lab 有 `kernel/stats.c`、`sprintf.c` 之类的文件，一并移植，并注册到 `OBJS`、设备表。
- **bcache**（lock lab 的另一半，若组里做过）：课件没有要求，可以不做。如果移植，注意与 bigfile 的大 `FSSIZE` 一起测试。

### 4.5 读写自旋锁（RWSpinlock）

- 在 `spinlock.c/.h`（或新文件 `rwspinlock.c/.h`）中实现 `read_acquire/read_release/write_acquire/write_release`。
- **防饿死**：写者优先，或者用公平的票据锁。有写者等待时新读者不得进入。写进注释，这是面试会问的点。
- **应用到 `itable.lock`**（课件建议）：`iget` 中的查找是读，但命中后要增加 `ref`，空槽分配是写。做法：先在读锁下查找，命中时用原子操作增加 `ref`，未命中则释放读锁、拿写锁后**重新查找**再分配；`iput`/`idup` 中改 `ref` 也要与之配合，`ref` 降到 0 的回收路径要拿写锁。不要在中断上下文里用它。
- 写一个测试程序（例如 `rwlktest`，或者来源 lab 已有的测试），多进程并发 `open/stat`，同时有进程创建、删除文件，验证不死锁、不丢 inode；`usertests` 中的 `concreate`、`fourfiles` 等也要通过。

### 4.6 文件系统（fs lab）

- **大文件（双级间接块）**：`NDIRECT` 12 → 11，`addrs[NDIRECT+2]`，`MAXFILE = NDIRECT + NINDIRECT + NINDIRECT*NINDIRECT`；`bmap` 和 `itrunc` 都要处理双级间接块；`struct dinode` 必须保持整除 `BSIZE`。
  - `FSSIZE`：`bigfile` 测试要求约 65803 块，需要把 `FSSIZE` 从 4000 改到 200000（lab 的值）。改后 `fs.img` 约 200MB，`mkfs` 和 CI 时间会增加。确认 `test-xv6.py crash`、`grade-lab-sched` 仍能在超时内完成。
  - 磁盘格式改变：`mkfs/mkfs.c` 共用 `kernel/fs.h`，要 `make clean` 后重新生成 `fs.img`。
- **symlink**：`T_SYMLINK`、`O_NOFOLLOW`、`sys_symlink`；`sys_open` 中跟随链接，**深度上限 10**（或 lab 的值），超过返回 -1（死循环检测）。目标不存在时 `symlink` 仍然成功。与 sandbox 白名单的关系见 4.1。
- 验证：`bigfile`、`symlinktest`、`usertests`（会写大量数据，注意耗时）。

## 5. 系统调用编号

1–22 是上游，23–29 是调度框架（`getpinfo`…`getpriority`）。新调用从 30 开始，按整合顺序分配，并在 `kernel/syscall.h` 中按功能加注释分组。建议：

| 编号 | 调用 |
|---|---|
| 30 | trace |
| 31 | sysinfo |
| 32–33 | sandbox 及白名单相关（按来源 lab，可能是一个或两个调用） |
| 34 | sigalarm |
| 35 | sigreturn |
| 36 | pgaccess |
| 37 | vmprint / kpgtbl 等（如果来源 lab 做成了系统调用） |
| 38 | symlink |

ugetpid 不需要系统调用：它读 USYSCALL 共享页。

实际编号以落地顺序为准，最后在 `doc/integrate/syscalls.md` 中列一张总表（编号、用户态原型、来源 lab、测试程序）。用户态程序要用 `user.h` 的原型，不要硬编码编号。

## 6. 测试与回归

### 6.1 加入 UPROGS 的测试程序（课件要求）

至少：`usertests`（已有）、`kalloctest`、`cowtest`、`pgtbltest`、`symlinktest`、`bigfile`、`alarmtest`、`bttest`、`trace`、`sysinfotest`，以及 sandbox 和 rwlock 的测试，按来源 lab 的实际名字。

- 来源 lab 的 `usertests.c` 可能加了针对该 lab 的测试，例如 COW、bigfile 相关的。**以本仓库的 `usertests.c` 为基础**，只把这些新增的测试函数挑进来，不要整文件替换。
- 若某个测试程序依赖 lab 的特殊用户库函数（例如 `user/ulib.c` 中新增的函数），把这些函数一起移植。
- 来源 lab 的 `grade-lab-*` 脚本（依赖 `gradelib.py`）可以放到 `grade/` 目录下，改成从仓库根目录运行，形成 `make grade-integrate` 之类的一键测试。这一项可选，但对验收演示很有用。

### 6.2 每完成一项都要跑

```bash
make clean && make kernel/kernel fs.img           # 能编译（-Werror）
./test-xv6.py -q usertests                        # 快速回归
make qemu  →  运行本项的测试程序，全部通过
make fmt && git diff --exit-code                  # 格式
```

### 6.3 每完成一大块（4.x）跑一次完整回归

```bash
./grade-lab-integrate                             # 任务一的测试程序（32 项，约 10 分钟）
./test-xv6.py usertests                           # 完整 usertests（默认 SCHED=orig）
./grade-lab-sched                                 # 全部调度测试（较慢）
./grade-lab-sched -p percpu --usertests           # percpu + usertests，1 核与 3 核
./test-xv6.py crash || ./test-xv6.py crash        # 日志恢复
```

另外，在 `SCHED=percpu CPUS=3` 下手工运行一遍新加的测试程序，特别是 `kalloctest`、`cowtest`：多核加每 CPU 调度，最容易暴露并发问题。

失败时：调度相关失败会打印时间线，见 [`doc/testing.md`](doc/testing.md)；先 `git stash` 回到上一项确认是本项引入的问题。

## 7. 工程规范（课件要求 1）

- **目录结构**：保持 xv6 的 `kernel/ user/ mkfs/` 扁平结构，`tools/`、`doc/` 已有。**不要把 `kernel/` 拆成子目录**：`Makefile`、`grade-lab-sched`、`tools/mkskeleton` 都按 `kernel/sched_*.c` 等路径工作，拆分会牵连很多地方。用文件名前缀和文档说明模块划分：在 `doc/integrate/layout.md` 中列出每个模块（调度、系统调用工具、trap/调试、虚拟内存、物理内存、锁、文件系统）对应的文件。如果组里决定要拆目录，单独开一个提交，放在所有功能完成之后做，并同时修改上面三处。
- **Makefile**：新增文件全部登记；可以给测试程序分组（例如 `LAB_TEST_PROGS`）并加注释。
- **注释**：核心数据结构（`kmem[]`、引用计数数组、rwspinlock、`struct proc` 新字段、dinode 布局）和关键逻辑（COW 缺页、偷取、`bmap` 双级间接、symlink 解析、`iget` 读写锁）要有说明"为什么"的注释，不只是"做什么"。

## 8. 产出（报告素材）

在 `doc/integrate/` 下维护：

- `sources.md`：来源盘点（第 2 节）。
- `syscalls.md`：系统调用总表（第 5 节）。
- `layout.md`：模块与文件对照（第 7 节）。
- `NOTES.md`：每项移植的适配点、遇到的冲突与解决方法、测试结果（通过数 / 截图位置）。报告"2.3.1 任务一"直接从这里取材。报告草稿在 `report-figures` 分支（PR #10）的 `doc/report-task2.md`，其中任务一部分目前写着"待补充"。

## 9. 完成清单（对照课件任务 1）

状态（第二轮复核后）：功能全部移植，`./grade-lab-integrate` 32/32；长测试（完整 usertests、bigfile、rwlktest 失败率）在本地跑，见 [`doc/integrate/NOTES.md`](doc/integrate/NOTES.md) §4.4。

- [x] 统一目录结构，模块说明（`layout.md`）
- [x] Makefile 完整，测试程序全部在 UPROGS 中（`LAB_TEST_PROGS`）
- [x] 核心数据结构与关键逻辑有注释
- [x] kalloctest、cowtest、pgtbltest、symlinktest 等测试通过（`./grade-lab-integrate`）
- [ ] 完整 usertests 通过（本地：`./test-xv6.py usertests`）
- [x] trace
- [x] sysinfo
- [x] sandbox（含路径白名单拦截；64 位掩码）
- [x] backtrace，并在 panic 中调用（`bttest`；`make qemu PANICTEST=1` 后 `bttest panic`）
- [x] alarm（sigalarm / sigreturn）
- [x] vmprint
- [x] pgaccess
- [x] ugetpid（共享页加速）
- [x] superpages（可配置：`SUPERPAGE=0/1`）
- [x] COW fork
- [x] per-CPU 空闲链表的物理内存分配器 + 偷取
- [x] RWSpinlock，应用于 `itable.lock`，带防饿死
- [x] 双级间接块（大文件）
- [x] symlink，带死循环深度检测
- [x] 回归：`grade-lab-sched`、`grade-lab-integrate`、`crash`
- [ ] 回归：`grade-lab-sched -p percpu --usertests`（本地）
- [ ] PR：`integrate` → `main`，CI 通过

任务 3（网络）、任务 4（mmap）、任务 5（安全）由各自负责的组员在 `integrate` 完成后的基础上开分支做，本次整合不包含它们。但要注意：mmap 会复用 COW 与缺页处理，sandbox 与任务 5 的"沙箱"有交集，接口和注释要写清楚，方便他们接着做。
