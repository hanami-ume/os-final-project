# 验收演示与截图指南（任务一、任务二）

本文写给验收前在本地准备的组员：怎样拉取代码、编译、逐项演示功能、截哪些图，以及面试时可能被问到的问题。报告正文在 [`doc/report.md`](../report.md)，其中的【截图 x-y】编号与本文一致。

---

## 1. 准备环境

Ubuntu 24.04（或 WSL2 下的 Ubuntu）：

```bash
sudo apt-get update
sudo apt-get install -y git build-essential gcc-riscv64-linux-gnu qemu-system-misc python3
```

只在需要运行 `make fmt` 时安装 clang-format 20（18 不认识 `.clang-format` 中的 `BreakAfterReturnType`）：

```bash
sudo apt-get install -y clang-format-20 && sudo ln -sf /usr/bin/clang-format-20 /usr/local/bin/clang-format
```

WSL2 下不要在 `/mnt/c`、`/mnt/e` 等 Windows 盘上编译和运行：`fs.img` 约 200 MB，在 Windows 盘上读写很慢，`usertests` 会慢好几倍。放在 Linux 侧，例如 `~/os-final-project`。

## 2. 拉取代码

第一次：

```bash
git clone git@github.com:hanami-ume/os-final-project.git ~/os-final-project
```

```bash
cd ~/os-final-project && git checkout integrate
```

已经 clone 过，更新到远端最新（会丢弃本地未提交的修改，先确认没有要保留的东西）：

```bash
git fetch origin && git checkout integrate && git reset --hard origin/integrate
```

## 3. 编译

```bash
make clean && make kernel/kernel fs.img
```

`fs.h` 或 `FSSIZE` 变化后必须 `make clean`，否则旧的 `fs.img` 与新内核的磁盘格式不一致。第一次生成 `fs.img` 需要十几秒。

常用的编译选项（都可以加在 `make qemu` 后面，改选项前先 `make clean`）：

| 选项 | 默认 | 作用 |
|---|---|---|
| `SCHED=orig/rr/prio/mlfq/percpu` | `orig` | 调度策略，方案 A 是 `percpu` |
| `CPUS=n` | 3 | CPU 数，`rwlktest` 需要 4 |
| `SUPERPAGE=0/1` | 1 | 内核直接映射是否使用 2 MiB 超级页 |
| `PANICTEST=0/1` | 0 | 为 1 时 `bttest panic` 会让内核 panic（演示 panic 回溯） |
| `PCPU_STEAL`、`PCPU_AFFINITY`、`PCPU_POLL` | 开 | percpu 的三个机制，设为 0 做对照实验 |

启动后退出 QEMU：先按 `Ctrl-a`，松开，再按 `x`。

## 4. 任务一：逐项演示与截图

除特别说明外，都在下面这个配置里做（多核加每 CPU 调度，最能说明集成后的功能在并发下正确）：

```bash
make clean && make qemu SCHED=percpu CPUS=3
```

| 截图 | 在 xv6 中运行 | 截图中应能看到 |
|---|---|---|
| 1-1 | `trace 32 grep hello README`<br>`trace 0x20000000000 ln -s README rl`<br>`sysinfotest` | 4 行 `syscall read -> …`；1 行 `syscall symlink -> 0`（41 号调用，证明掩码是 64 位）；`OK (freemem=…, nproc=…)` |
| 1-2 | `sandbox 0x800 - sbtest getpid`<br>`sandbox 0x8000 README sbtest forkpath`<br>`sbtest symlink`<br>`sbtest highmask` | `getpid ret -1` 且 `alive`；`README ok`、`cat denied`；`symlink bypass blocked`；`highmask symlink -1 sigalarm -1 getpid ok` |
| 1-3 | `bttest`，然后退出 QEMU，在宿主机运行 `riscv64-linux-gnu-addr2line -e kernel/kernel <前三个地址>` | `test bttest: OK (4 frames)`；addr2line 的三行分别落在 `sysproc.c`、`syscall.c`、`trap.c` |
| 1-5 | `alarmtest` | `test0`–`test3` 全部 `passed` |
| 1-6 | `pgtbltest` | `vmprint_test` 打印的三级页表（`0x3fffffd000` 一行权限为 `RU`，即 USYSCALL 页）；`ugetpid_test: OK`；`ksuper_test` 的两行计数；`pgtbltest: all tests succeeded` |
| 1-8 | `cowtest` | `ALL COW TESTS PASSED` |
| 1-9 | `kalloctest` | test1 的 `kmem` 统计（每个 CPU 一行）和 `tot=`；test2 的 `total free number of pages`；`test1`–`test4 OK` |
| 1-11 | `symlinktest`<br>`ln -s /a /b`<br>`ln -s /b /a`<br>`cat /a` | `test symlinks: ok`、`test concurrent symlinks: ok`；`cat: cannot open /a`，系统没有挂起 |
| 1-12 | `bigfile`（2–5 分钟） | `wrote 65803 blocks`、`bigfile done; ok` |

需要换配置的几张：

| 截图 | 配置 | 在 xv6 中运行 | 截图中应能看到 |
|---|---|---|---|
| 1-4 | `make clean && make qemu PANICTEST=1` | `bttest panic` | `panic: bttest: deliberate panic (PANICTEST=1)`，紧接着 `backtrace:` 和若干地址，内核停止响应 |
| 1-7 | 默认配置和 `make clean && make qemu SUPERPAGE=0` 各一次 | `pgtbltest` | 默认：`kernel L1/L2 leaf PTEs: 95`，`ksuper_test: OK`；`SUPERPAGE=0`：L1/L2 叶子为 0、L0 叶子 49220，`ksuper_test` 失败。两次的输出并排放 |
| 1-10 | `make clean && make qemu SCHED=percpu CPUS=4` | `rwlktest`<br>`itablerwtest` | `rwlktest: 4/4 CPUs succeeded`；`itablerwtest: OK` |

宿主机上的一键测试（截图 1-13、1-14）：

```bash
./grade-lab-integrate
```

应看到 7 个套件、`Score: 33/33`，约 10 分钟。rwlktest 的两个套件如果显示 `OK (…) on attempt 2`，说明第一次遇到了宿主机时序抖动后重试通过，原因见报告 2.3.1（4）问题 5。

```bash
./test-xv6.py usertests
```

应看到 `ALL TESTS PASSED`。`writebig`、`diskfull` 等测试单项就要几分钟到几十分钟，整体 30–60 分钟，机器慢时加 `--test-timeout 3600`。

## 5. 任务二：演示与截图

| 截图 | 配置 | 在 xv6 中运行 / 宿主机命令 | 截图中应能看到 |
|---|---|---|---|
| 2-1 | `make qemu SCHED=percpu CPUS=3` | `schedinfo` | `policy=percpu ncpu=3`、各层配额、`steal=1 wake_affine=1 idle_poll=100000`、每 CPU 统计 |
| 2-2 | `make qemu SCHED=percpu CPUS=1` | `mlfqtest` | 6 个 `test mlfq_xxx: OK` |
| 2-3 | `make qemu SCHED=percpu CPUS=3` | `smptest` | 每项测得的数据和 `smptest: ALL 10 TESTS PASSED` |
| 2-4 | 宿主机 | `./grade-lab-sched -p percpu` | 7 个套件全部 `OK`，`Score: 69/69` |
| 2-5 | `make qemu SCHED=percpu CPUS=3 PCPU_STEAL=0` | `smptest smp_steal` | `0 steals`、`FAIL: no process was stolen`，以及之后自动打印的各 CPU 时间线 |
| 2-6 | `make qemu SCHED=percpu CPUS=3 PCPU_AFFINITY=0` | `smptest smp_affinity` | 大量迁移、`FAIL` |
| 2-7 | 默认与 `PCPU_POLL=0` 各一次 | `schedviz -s mixed`（各 3 次） | `SUMMARY` 行的 `span`、`wait` 对比 |
| 2-8 | `SCHED=orig CPUS=3` 与 `SCHED=percpu CPUS=3` | `schedviz cpu` | orig 每 tick 换进程、`migr` 约 10；percpu 长时间运行同一进程、`migr` 为 0 或 1 |
| 2-9 | `SCHED=rr CPUS=1` 与 `SCHED=percpu CPUS=1` | `schedviz mixed` | RR 末尾有空转、I/O 进程 `wait` 约 15；percpu 没有空转、`wait` 约 1 |

每换一次 `SCHED`、`CPUS` 以外的编译参数都要先 `make clean`。全部调度测试：

```bash
./grade-lab-sched
```

```bash
./grade-lab-sched -p percpu --usertests
```

前者 218 项，约 15 分钟；后者在 percpu 下另跑 1 核、3 核 `usertests`，约 20 分钟。

## 6. 截图的建议

终端窗口宽度设为 120 列左右，字号放大到报告里能看清。命令行和关键输出要在同一张图里，截图前可以先 `clear`（xv6 没有 `clear`，可以在宿主机终端里清屏后再 `make qemu`）。需要对比的两张图（1-7、2-8、2-9）左右或上下并排，标注配置。长输出（`pgtbltest`、`kalloctest`）只截关键部分，并在报告图注里说明截取了哪一段。

## 7. 面试时可能被问到的问题与回答要点

**集成的方法**：lab 代码和本仓库没有共同历史，上游版本也更新（`printk`、`kfork`、`pause`），所以没有 merge，而是逐项取 diff、读懂、手工落地，每项一个提交，每项都跑回归。来源和选择理由在 `doc/integrate/sources.md`。

**系统调用号为什么从 30 开始**：23–29 被调度框架占用。掩码改成 64 位，是因为编号超过 31 之后 `argint` 读的 32 位掩码无法表示。

**sandbox 如何防止用软链接绕过白名单**：路径解析时记录解析后的真实路径 `resolved`，`open` 等调用对参数路径和真实路径都检查；受限进程不能再调用 `interpose` 放宽策略。匹配规则是去掉开头 `./` 后整串相等。

**alarm 为什么放在 `sched_clock()` 之前**：先改好陷阱帧，再让调度器决定是否让出 CPU，进程下次回到用户态一定会进入处理函数；`sigreturn` 返回原 `a0`，因为 `syscall()` 会把返回值写进 `a0`。

**每 CPU 分配器怎样避免死锁**：同一时刻最多持有一把 `kmem` 锁：在受害者锁下摘下一批页，放掉这把锁，再拿自己的锁挂上。为什么一次偷一批、为什么留 `LOCAL_RESERVE` 页：减少跨 CPU 偷取次数，避免两个 CPU 来回互偷。

**引用计数为什么是全局原子数组**：任何 CPU 都可能增减任何页的引用，放进每 CPU 结构就要同时拿多把锁；原子操作不需要锁，也就不会和 `kmem` 锁形成锁顺序问题。

**COW 在内核写用户内存时怎么处理**：`copyout` 不经过缺页，所以它发现目标页没有 `PTE_W` 时主动调用 `vmfault()`。内存不足时：`usertrap` 中让出 CPU 重试最多 20 tick（`cow_wait`），`copyout` 可能持有自旋锁，不能睡，直接失败。

**超级页和 COW 冲突吗**：本仓库的超级页只用于内核直接映射，用户页都是 4 KiB，所以没有冲突。`SUPERPAGE=0` 可以关掉，`task1-nosuperpage` 套件验证开关有效。

**读写锁怎样防止写者饿死**：写者第一步把 `writers` 加 1，新读者看到 `writers` 非 0 就等待；读者加入后再检查一次 `writers`，发现有写者登记就退出重来。代价是写者很多时读者可能饿死，`itable` 写少读多，可以接受。

**`iget` 的读写锁怎样保证正确**：命中路径在读锁下原子增加 `ref`；`ref` 从 1 降到 0 必须持写锁，所以读锁下看到 `ref > 0` 的槽不会被回收。未命中时换写锁后必须重新扫描，因为两把锁之间别人可能已经分配了同一个 inode。

**双级间接块后的最大文件**：11 + 256 + 256 × 256 = 65803 块；`dinode` 仍是 64 字节。`FSSIZE` 改成 200000 是 `bigfile` 的需要，代价是 `fs.img` 约 200 MB、`usertests` 变慢。

**符号链接的环怎样检测**：展开次数超过 10 就失败；用迭代而不是递归，因为内核栈只有一页。

**rwlktest 偶尔 3/4 是不是锁有问题**：不是。测试假设 CPU 3 忙等期间 CPU 1 已经进入 `write_acquire`，QEMU 的 vCPU 线程被宿主机挂起时这个假设不成立，此时读者先拿到锁符合写者优先语义。评分脚本对这两个套件最多重试 3 次。

**任务二相关**：锁顺序为什么是 `p->lock` → 队列锁、boost 为什么用代数、为什么要空闲轮询、偷取为什么拿最高层的队尾，见报告 2.3.2（1）④ 和（2）③④。
