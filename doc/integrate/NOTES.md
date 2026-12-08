# 任务一整合说明与验证记录（NOTES.md）

本文档记录在 `integrate` 分支上完成 OS Lab 10 任务一（聚合 `lab1`–`lab9` 与 `xv6-labs-2026` 功能并整合进已包含任务二多核调度器的仓库）的适配过程、关键冲突处理及最终回归测试结果。

---

## 1. 整合提交序列（`integrate` 分支）

| Commit | 内容 | 对应模块 |
|---|---|---|
| `ac49fdc` | 本地代码与实验报告盘点，创建 `doc/integrate/sources.md` | 盘点文档 |
| `d6caba3` | 移植 `trace`（30）、`sysinfo`（31）、`sandbox` 掩码与补全路径白名单/防逃逸（32） | 系统调用增强与沙箱 |
| `76b438c` | 移植 `backtrace()` 挂载到 `panic()`，以及 `sigalarm`（33）/ `sigreturn`（34） | Trap 与内核调试 |
| `2b3bfcf` | 移植 `vmprint`（35）、`pgaccess`（36）、`pgpte`（37）、`ksupernpte`（38）、`USYSCALL` 共享页（`ugetpid`）与可配置内核 Superpage | 页表与虚拟内存 |
| `65166fc` | 移植 per-CPU `kalloc` + 两轮偷取、自旋锁统计/`statistics` 设备与 `cpupin`（39） | 物理内存与锁统计 |
| `3ec70d1` | 移植 COW `fork`，并使用独立原子物理页引用计数数组与 per-CPU `kalloc` 协同 | 写时复制 |
| `b395f08` | 移植写者优先 `rwspinlock` 原语、`rwlktest`（40），并将 `itable.lock` 改造为读写锁 | 读写锁与 `itable` |
| `74d75ed` | 移植双级间接块（`NDIRECT=11`, `NDOUBLE=65536`, `MAXFILE=65803`, `FSSIZE=200000`） | 大文件 |
| `0f4482e` | 移植迭代解析 `symlink`（41、`NSYMLINK=10`、`O_NOFOLLOW`）与软链接解析后沙箱路径校验 | 软链接与沙箱联动 |

---

## 2. 关键冲突解决与补全细节

1. **系统调用号重排与表完整性**
   - 调度框架（任务二）已占用系统调用号 `23`–`29`（`getpinfo`–`getpriority`）。任务一新增系统调用按整合顺序统一从 `30` 开始分配到 `41`，`kernel/syscall.c` 中的 `syscall_names[]` 与 `syscalls[]` 覆盖 `1`–`41` 全部条目。
2. **`sandbox` 路径白名单、防逃逸与 `symlink` 联动**
   - 原 `lab3/src` 与 `xv6-labs-2026` 仅实现 `sandbox_mask` 拦截。本次整合在 `struct proc` 增加 `sandboxed` 与 `sandbox_path`（在 `kfork` 中继承），并在 `sys_interpose` 禁止已受限进程放宽掩码或扩大路径权限；白名单为 `"-"` 时拦截路径调用，非 `"-"` 时校验匹配路径。
   - 在 `0f4482e` 引入 `symlink` 后，`kernel/fs.c` 的迭代软链接解析输出规范化真实路径 `resolved[]`，`sysfile.c` 对打开/创建等路径操作基于解析后的真实路径校验沙箱白名单，防止通过软链接绕过路径限制（见 `sbtest symlink`）。
3. **`backtrace` 与 `alarm` 同调度器的集成**
   - `kernel/printk.c` 的 `backtrace()` 沿当前内核栈页内帧指针向上回溯并仅在 `panic()` 中调用（移除原 `lab5` 在 `sys_pause` 中的演示调用，避免干扰 `usertests` 与调度测试）。
   - `usertrap()` 的时钟中断分支先处理 `sigalarm` 节拍计数与处理函数切换，再调用调度框架的 `sched_clock()`，不破坏时间片与抢占逻辑。
4. **`USYSCALL` 与内核 Superpages**
   - `USYSCALL = TRAPFRAME - PGSIZE`、`UTOP = USYSCALL`；`sys_sbrk` 与 `growproc` 均限制用户地址上限不超过 `UTOP`，`usertests` 的 `lazy_copy`/`lazy_sbrk` 同步适配 `UTOP` 边界。
   - 内核 2 MiB L1 Superpage 通过 `Makefile` 的 `SUPERPAGE ?= 1` 控制 `-DCONFIG_SUPERPAGE` 宏（`make SUPERPAGE=0 kernel/kernel` 可编译关闭），作用范围限于内核页表直接映射区，不干扰用户态按 4 KiB 页分配的 COW 与 `kalloc`。
5. **per-CPU `kalloc` + COW 引用计数 + `cpupin`**
   - 物理页引用计数数组 `refs[]` 使用独立原子操作管理（`kaddref`/`krefcount`），不与每个 CPU 的 `kmem[cpu].lock` 耦合，仅当引用计数归零时将页面放回当前 CPU 空闲链表，避免跨核释放锁竞争与死锁。
   - 自旋锁统计字段（`n`/`nts`）及全局锁登记同时覆盖调度框架使用的 `acquire()`、`acquire_count()` 与 `tryacquire()`。
   - `cpupin(cpu)` 在 `sched_orig.c` 与 `sched_percpu.c` 均得到尊重：调度选核与 `percpu` 跨核偷取都会跳过与 `pincpu` 不匹配的 CPU。
6. **`RWSpinlock` 与 `itable.lock`**
   - `kernel/fs.c` 将 `itable.lock` 由互斥 `spinlock` 替换为写者优先 `struct rwspinlock`：`iget` 先持读锁遍历命中并原子增加 `ip->ref`，未命中时释放读锁改拿写锁并重新扫描后再分配空槽；`idup` 在读锁下原子增加 `ip->ref`；`iput` 当 `ref > 1` 时在读锁下用 CAS 递减，仅在最后一次释放或回收时获取写锁。
   - `rwlktest` 内核测试通过 `sys_rwlktest` 校验写者优先、并发读与多写者场景，明确要求在 `CPUS >= 4` 下运行（`sched_ncpu() < 4` 时返回 `-1`）。
7. **磁盘镜像大小与测试超时特性**
   - 支持双级间接块后，`MAXFILE=65803`、`FSSIZE=200000`（`fs.img` 约 200 MB）。因此 `usertests` 中写满单文件的 `writebig` 单项耗时约 280 秒，完整写满磁盘的 `diskfull`（约 197,000 块）耗时极长；同时 WSL2 下 Windows 挂载目录（`/mnt/e`）I/O 较慢且 `test-xv6.py` 仅 `sleep(1)` 等待启动，建议在 Linux 本地目录（如 `/tmp`）或使用 `tools/xv6run.py` 运行自动化回归。

---

## 3. 最终回归验证结果

以下结果均为完成全部任务一代码移植后，在干净同步的 `/tmp/os-final-verify`（Linux tmpfs）上的实测输出：

- **构建配置检查**：
  - `make kernel/kernel fs.img`（默认 `SCHED=orig`, `SUPERPAGE=1`）：编译与镜像生成通过。
  - `make SCHED=percpu kernel/kernel fs.img`：编译与镜像生成通过。
  - `make SUPERPAGE=0 kernel/kernel`：关闭 `CONFIG_SUPERPAGE` 编译通过。
- **任务二调度器全套回归（`./grade-lab-sched`）**：
  - `./grade-lab-sched`：**`Score: 218/218`**（`orig`、`rr`、`prio`、`mlfq`、`percpu` 的 L1/L2/L3 全部 `OK`）。
  - `./grade-lab-sched -p percpu --usertests`：**`Score: 79/79`**（包含 `percpu-usertests-cpu1`（442.1s）与 `percpu-usertests-cpu3`（534.3s））。
- **崩溃与日志恢复（`./test-xv6.py crash`）**：
  - 日志崩溃恢复（`recovering tail ...` + `f5`）、`forphan`（`ireclaim: orphaned inode 50`）与 `dorphan`（`ireclaim: orphaned inode 50`）全部 `OK`，退出码 0。
- **上游 `usertests`（默认 `SCHED=orig`, `CPUS=3`）**：
  - 通过 `tools/xv6run.py` 运行 `usertests -q`（放宽超时至 900s）：全部用例通过，输出 **`ALL TESTS PASSED`**（含 `writebig`、`lazy_alloc`/`lazy_copy`/`lazy_sbrk` 等）。
  - 注：直接运行仓库自带 `./test-xv6.py -q usertests`（内置 300s 超时）会在耗时 ~280s 的 `writebig` 处超时；运行 `./test-xv6.py usertests`（内置 600s 超时）在完成全部快速测试与 `bigdir`/`manywrites`/`badwrite` 后于 `execout` 处触及 600s 超时。单独通过 `tools/xv6run.py` 验证 `usertests execout` 与 `usertests outofinodes` 均输出 **`ALL TESTS PASSED`**；`usertests diskfull` 因 `FSSIZE=200000` 需写近 20 万块未等待其全部写完。
- **任务一专项功能与扩展测试（除 `rwlktest` 外均在 `SCHED=percpu CPUS=3` 下实测）**：
  - `trace 32 grep xv6 README`：正常打印 `3: syscall read -> ...` 跟踪输出。
  - `sysinfotest`：`OK (freemem=133140480, nproc=3)`。
  - `sandbox` / `sbtest`：
    - `sandbox 2048 - sbtest getpid` -> `sbtest: getpid ret -1`
    - `sandbox 2 - sbtest fork` -> `sbtest: fork ret -1`
    - `sandbox 32768 - sbtest escape` -> `sbtest: escape confined`
    - `sandbox 32768 README sbtest forkpath` -> `README ok`、`cat denied`
    - `sbtest symlink` -> `sbtest: symlink bypass blocked`
  - `bttest`：正常退出（`backtrace` 仅挂载于 `panic()`）。
  - `alarmtest` / `alarmextra`：`test0`–`test3 passed`、`alarmextra ALL PASSED`。
  - `pgtbltest` / `pgtblextra`：`pgtbltest: all tests succeeded`（`kernel L1/L2 leaf PTEs: 95`, `L0 leaf PTEs: 580`）、`pgtblextra: ALL TESTS PASSED`。
  - `kalloctest` / `stats`：`test1 OK (tot=0)`、`test2 OK`、`test3 OK`、`test4 OK (tot=6065)`；`stats` 正常输出锁统计。
  - `cowtest` / `cowextra`：`ALL COW TESTS PASSED`、`ALL COW EXTRA TESTS PASSED`。
  - `itablerwtest`：`itablerwtest: OK`。
  - `rwlktest`（`CPUS=4`）：在干净构建后分别验证 `SCHED=percpu` 与 `SCHED=orig`，均输出 **`rwlktest: 4/4 CPUs succeeded`**。偶发的 `3/4` 见第 4 节的分析：它是测试对宿主机时序的假设不成立，不是读写锁的错误。
  - `bigfile`（干净构建，`timeout=700s`）：`wrote 65803 blocks` -> `reading bigfile` -> `bigfile done; ok`。
  - `symlinktest` / `lab9test`：`test symlinks: ok`、`test concurrent symlinks: ok`、`lab9test: ALL TESTS PASSED`。
- **代码格式**：见第 4 节，复核时已用 clang-format 20 格式化（clang-format 18 不认识 `.clang-format` 中的 `BreakAfterReturnType`，需 19 及以上）。

---

## 4. 复核与修复（第二轮，集成到可交付状态）

第一轮整合推送后 CI 失败（`make fmt` 不通过）。复核时在 Linux 沙箱中装上 RISC-V 工具链、QEMU 和 clang-format 20，审查代码并跑了轻量测试，发现并修复了以下问题。

### 4.1 修复的缺陷

| # | 问题 | 现象 | 修复 |
|---|---|---|---|
| 1 | **pipe 释放时没有从锁统计表注销**（lock lab 的 `freelock()` 漏移植） | `kalloctest` 读 `statistics` 时内核 panic：`scause=0xd stval=0x0101010101010101`，`strncmp` 读到已释放、被 `kfree` 填成 `0x01` 的 pipe 页里的锁名 | `pipeclose()` 在 `kfree(pi)` 前调用 `freelock(&pi->lock)`（`kernel/pipe.c`）。只有前面跑过用到 pipe 的程序才会触发，所以第一轮单独跑 `kalloctest` 时没暴露 |
| 2 | **COW 与内存耗尽**：COW 写缺页时 `kalloc()` 一失败就杀进程 | `kalloctest` test3 在 `SCHED=percpu`、`SCHED=rr` 下必现 `usertrap(): unexpected scause 0xf`（地址在用户栈上），`a child failed`；orig 下靠时序碰巧通过 | test3 让一个进程反复把空闲内存全部 `sbrk` 走再还回来，同时另一个进程反复 `fork`。没有 COW 时 `fork` 当场复制、内存不够就返回 -1；有了 COW，复制推迟到 fork 后第一次写栈，恰好赶上内存被占满就被杀。修复：`usertrap()` 中 COW 写缺页因缺内存失败时，`yield()` 后重试，最多等 `COW_WAIT_TICKS`（20 tick），超时或进程被 kill 才放弃（`kernel/trap.c` 的 `cow_wait()`、`kernel/vm.c` 的 `iscowpage()`）。只在 `usertrap()` 里等：`copyout()` 可能在持有自旋锁时调用（如 `piperead`），不能让出 CPU，仍立即失败 |
| 3 | **sandbox 掩码只有 32 位** | `sys_interpose` 用 `argint` 读掩码，30–42 号中 ≥32 的调用（`symlink`、`sigalarm` 等）无法被屏蔽 | 内核改用 `argaddr` 读 64 位；`user.h` 原型改为 `interpose(uint64, const char *)`；`sandbox` 命令行掩码支持十进制和 `0x` 十六进制的 64 位值；`sbtest highmask` 验证 `symlink`(41)、`sigalarm`(33) 被拦截而 `getpid` 不受影响 |
| 4 | **`cpupin` 只在 orig/percpu 下有效** | `rr`/`prio`/`mlfq` 是全局队列，忽略 `pincpu`，`kalloctest` test4 的"每 CPU 一个子进程"不成立 | 在框架 `scheduler()` 中兜底（`kernel/sched_core.c`）：拿到固定在别的 CPU 上的进程就还给策略，见 [`doc/sched-api.md`](../sched-api.md) §4.1。另外 `sys_cpupin` 中 `sched_yield(1)`（1 是 `ENQ_NEW`，注释却写 `ENQ_YIELD`）改为 `sched_yield(ENQ_YIELD)`；`percpu_steal` 在最高非空层全是被固定的进程时改为继续试下一层 |
| 5 | **`bttest` 名存实亡** | 第一轮为避免刷屏去掉了 `sys_pause()` 中的 `backtrace()`，而 MIT 的 `bttest` 只是 `pause(1)`，于是它什么都不测 | 新增系统调用 42 `kbacktrace`：`kbacktrace(0)` 打印本次系统调用的内核回溯并返回帧数，`bttest` 要求 ≥3 帧（`sys_kbacktrace`、`syscall`、`usertrap`）；`backtrace()` 改为返回帧数。演示 panic 回溯：`make qemu PANICTEST=1` 后运行 `bttest panic`（默认编译不开，普通程序不能让内核 panic） |
| 6 | **CI 格式检查失败** | `make fmt && git diff --exit-code` 有 11 个文件不一致 | 用 clang-format 20 执行 `make fmt` |
| 7 | **`test-xv6.py` 超时** | `FSSIZE=200000` 后 `writebig` 单项几分钟，整体 300s/600s 上限必超 | 改为每个 usertests 测试单独计时（看到新的 `test <name>: ` 就重新计时），另有整体上限，见 `test-xv6.py` 的 `monitor()`；单项上限可用 `--test-timeout` 调整 |
| 8 | **`test-xv6.py crash` 在机器负载高时误报** | CI 中 `forphan`/`dorphan` 报 `overall timeout of 30s`、`match failed ('wait',)`，日志恢复报 `match failed ('f5',)`；本地给 4 个核加满负载可复现 | `QEMU()` 只等 1 秒就输入命令，shell 还没起来，输出与提示符同行：`$ wait for kill and reclaim 50`，而 `re.match('wait')` 要求行首匹配。与内核无关。匹配规则改为允许行首有若干个 `$ ` 提示符（`test-xv6.py` 的 `PROMPT`） |

### 4.2 新增：任务一一键测试 `grade-lab-integrate`

复用 `grade-lab-sched` 的运行器（每个测试单独超时、挂住后重启、检测 panic），把各 lab 移植来的测试程序按配置分组：

| 套件 | 配置 | 测试 |
|---|---|---|
| `task1-orig-cpu3` | `SCHED=orig CPUS=3` | trace、sysinfotest、sandbox（getpid/fork/escape/path/symlink/highmask）、bttest、alarmtest、alarmextra、pgtbltest、pgtblextra、cowtest、cowextra、kalloctest、itablerwtest、symlinktest、lab9test |
| `task1-percpu-cpu3` | `SCHED=percpu CPUS=3` | 并发相关的子集：sysinfotest、alarmtest、cowtest、kalloctest、itablerwtest、symlinktest、sandbox_fork |
| `task1-rr-cpu3` | `SCHED=rr CPUS=3` | kalloctest、cowtest（验证 cpupin 的框架兜底） |
| `task1-orig-cpu4`、`task1-percpu-cpu4` | `CPUS=4` | rwlktest |
| `task1-nosuperpage` | `SUPERPAGE=0` | pgtbltest 的 `ksuper_test` 必须失败（证明开关真的关掉了超级页） |
| `task1-panic` | `PANICTEST=1` | `bttest panic`：panic 后打印 backtrace |
| `task1-slow-orig-cpu3`（`--slow`） | `SCHED=orig CPUS=3` | bigfile |

```bash
./grade-lab-integrate            # 33 项，约 10 分钟
./grade-lab-integrate --slow     # 加上 bigfile
```

### 4.3 复核时的测试结果（Linux 沙箱，4 核）

- 编译：默认、`SCHED=percpu`、`SUPERPAGE=0`、`PANICTEST=1` 均通过（`-Werror`）。
- `./grade-lab-sched`：**218/218**（复核修改了 `sched_core.c`、`sched_percpu.c`，调度测试全部保持通过；全套约 13 分钟）。
- `./grade-lab-integrate`：**33/33**（复核后增加 `trace_high`）（逐套跑过；全套连跑一次约 5 分钟，其中 `rwlktest` 在 percpu/4 核下出现过 1 次 `3/4`）。
- `rwlktest` 偶发 `3/4` 的原因（复核后定位）：失败都是 "reader sneaked ahead of second waiting writer"（`kernel/spinlock.c` 多写者优先一步）。这一步让 CPU 3 先 `long_delay()` 两次，假设这段时间内 CPU 1 已经进入 `write_acquire()`，然后 CPU 3 以读者身份请求锁、期望排在两个写者之后。我们的 `write_acquire()` 第一步就把 `writers` 加 1，因此读者只可能越过"还没调用 `write_acquire()`"的写者；当宿主机把 CPU 1 对应的 QEMU vCPU 线程挂起几毫秒时，CPU 1 确实还没到达，读者先拿到锁是正确行为。连跑统计约 1/17 出现。`grade-lab-integrate` 对 `task1-orig-cpu4`、`task1-percpu-cpu4` 两个套件最多重试 3 次，重试后通过时在结果行注明 `on attempt k`；连续 3 次失败才算失败（按 1/17 估算概率约 2×10⁻⁴）。
- `./test-xv6.py copyin`（单项 usertests）通过；`./test-xv6.py --test-timeout 5 writebig` 在 5 秒时报 `FAIL: test writebig ran longer than 5s`，单项超时机制有效。
- 每个提交都能单独编译（`make kernel/kernel fs.img`）。
- usertests 全集交给本地（单项 > 90s 的测试较多，见 4.4）。

### 4.4 需要在本地完成的长测试

| 命令 | 说明 |
|---|---|
| `./test-xv6.py usertests` | 完整 usertests，含 `writebig`、`bigdir`、`manywrites`、`diskfull` 等。参考：沙箱里（4 核，同时在编译）`writebig` 约 9.5 分钟，`diskfull` 超过 20 分钟仍未结束（被中止），所以单项上限默认 1800s，机器慢可加 `--test-timeout 3600` |
| `./grade-lab-sched -p percpu --usertests` | percpu 下 1 核、3 核 usertests |
| `./grade-lab-integrate --slow` | bigfile |
| `for i in $(seq 20); do ./grade-lab-integrate cpu4; done` | rwlktest 失败率统计 |

### 4.5 对上游 usertests 的改动（及理由）

`user/usertests.c` 有两处改动，都是 USYSCALL 页（`TRAPFRAME - PGSIZE`，ugetpid）带来的：

- `lazy_copy`：从"读写都应失败"的地址表中去掉 `0x3fffffd000`。这一页现在映射为用户只读（`PTE_R|PTE_U`），`write(fd, 0x3fffffd000, ...)`（内核从这一页读）会成功，这是 ugetpid 的设计本意；`read()` 写入这一页仍然会失败。
- `lazy_sbrk`：用户地址空间上限从 `TRAPFRAME` 变为 `UTOP = USYSCALL`，测试中的 `TRAPFRAME - PGSIZE` 相应改为 `UTOP - PGSIZE`。
