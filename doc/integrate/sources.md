# 任务一功能来源盘点（sources.md）

本文档按 `AGENT.md` 第 2 节要求，对本地 `lab1`–`lab9`、`xv6-labs-2026`、`final-lab` 进行逐一盘点，明确各项功能的来源目录、分支、关键文件、测试程序、原始通过情况以及需要适配或补全之处。

---

## 1. 本地目录总览

| 目录 | 类型 / 状态 | 说明 |
|---|---|---|
| `lab1` | 非 git，文档 | 第 1 周环境搭建报告与文档，无内核代码 |
| `lab2` | 非 git，用户工具 | `src/` 含 `sleep.c`、`primes.c`、`find.c`、`sixfive.c`（util lab），无内核改动 |
| `lab3` | 非 git，源码与报告 | `src/` 与 `xv6-labs-2026`（`syscall` 分支工作区）基本一致；`第三周实验报告.pdf/.docx` 另记录了 `sandbox_path` 的部分代码 |
| `lab4` | git worktree（`xv6-labs-2026` `pgtbl` 分支，`d1eb62f`）+ 未提交修改 | `lab4/xv6` 含 `vmprint`、`pgaccess`、`ugetpid`、内核 `superpages` 及扩展测试 `pgtblextra` |
| `lab5` | git 仓库（`traps` 分支，`cdb46aa`）+ 未提交修改；`src/` 与之相同 | `lab5/xv6` 含 `backtrace`、`alarm`（`sigalarm`/`sigreturn`）及扩展测试 `alarmextra` |
| `lab6` | git 仓库（`cow` 分支，`04d468d`）+ 未提交修改；`submit/` 与之相同 | `lab6/xv6` 含 COW fork 及扩展测试 `cowextra` |
| `lab7` | 非 git，实验报告 | `第七周实验报告.pdf/.docx` 内附完整 `kalloc.c`（per-CPU 空闲链表 + 偷取）与 `rwspinlock` 源码；测试框架与 `statistics` 设备代码在 `xv6-labs-2026` 的 `origin/lock` 分支 |
| `lab8` | git 仓库（`xv6`、`xv6-rr`）+ 核心代码 | 调度实验（Lab 8），本仓库 `integrate` 基线已包含完整调度框架与 `percpu` MLFQ（任务二） |
| `lab9` | git 仓库（`fs` 分支，`cf6d180`）+ 未提交修改；`src/` 与之相同 | `lab9/xv6` 含双级间接块（bigfile）、`symlink` 及回归测试 `lab9test` |
| `xv6-labs-2026` | git 仓库，当前检出 `syscall` 分支（`99161db`）+ 未提交修改 | 含 `util`/`syscall`/`pgtbl`/`traps`/`cow`/`lock`/`fs`/`mmap`/`net` 等 MIT 2026 原版分支；当前工作区含 Lab 3 `trace`/`sysinfo`/`sandbox_mask`/`attack` 代码 |
| `final-lab` | 非 git，课件与模板 | 含 `oslab_9.pdf`、`oslab_10.pdf`、`期末实验报告模板.docx` |

---

## 2. 功能来源对照表

| 功能 | 来源目录 / 分支 | 关键文件 | 测试程序 | 原来是否通过 | 备注 / 适配要点 |
|---|---|---|---|---|---|
| `trace` | `xv6-labs-2026`（`syscall` 分支工作区） / `lab3/src` | `kernel/syscall.c`, `kernel/syscall.h`, `kernel/sysproc.c`, `kernel/proc.h`, `kernel/proc.c`, `user/trace.c`, `user/user.h`, `user/usys.pl` | `trace` | ✅（报告与 `lab3/res.md` 验证通过） | 编号需改为 ≥ 30（避开 23–29 调度系统调用）；`syscall_names[]` 需覆盖本仓库全部系统调用（含 23–29 及新增调用）；`trace_mask` 在 `allocproc`/`freeproc` 清零并在 `kfork` 继承 |
| `sysinfo` | `xv6-labs-2026`（`syscall` 分支工作区） / `lab3/src` | `kernel/sysinfo.h`, `kernel/kalloc.c` (`freemem`), `kernel/proc.c` (`nproc`), `kernel/sysproc.c` (`sys_sysinfo`), `kernel/defs.h`, `user/sysinfotest.c`, `user/user.h`, `user/usys.pl` | `sysinfotest` | ✅（报告验证通过） | `sys_sysinfo` 使用本仓库签名 `copyout(p->pagetable, p->sz, ...)`；接入 per-CPU `kalloc` 后，`freemem()` 需改为遍历 `kmem[0..NCPU-1]` 统计各 CPU 空闲链表页数 |
| `sandbox`（掩码拦截） | `xv6-labs-2026`（`syscall` 分支工作区） / `lab3/src` | `kernel/syscall.c`, `kernel/sysproc.c` (`sys_interpose`), `kernel/proc.h`, `kernel/proc.c`, `user/sandbox.c`, `user/sbtest.c`, `user/exec.sh` | `sandbox` / `sbtest` | ⚠️ 掩码与 fork 继承通过；路径白名单未实装 | `lab3/mask.md` 与源码均只完成了 `sandbox_mask` 系统调用号掩码及 `kfork` 继承，`sys_interpose` 读取 `path` 后未保存与校验 |
| `sandbox`（路径白名单 + 防逃逸） | **已基于本地规范与报告补全实现** | `kernel/proc.h`, `kernel/proc.c`, `kernel/sysproc.c`, `kernel/syscall.c`, `kernel/sysfile.c`, `kernel/fs.c` | `sbtest`（`getpid`/`fork`/`escape`/`forkpath`/`symlink`） | ✅（按 `grade-lab-syscall` 与 `sbtest` 规范补全并通过） | `lab3/第三周实验报告.pdf` 提及 `p->sandbox_path`，`xv6-labs-2026/grade-lab-syscall` 与 `user/sbtest.c` 定义了语义：白名单 `"-"` 拦截所有路径类调用；非 `"-"` 时仅放行匹配路径；已受限进程再次调用 `interpose` 不得削弱/放宽限制；接入 `symlink` 后对打开/创建/删除/链接等解析后真实路径（`resolved[]`）执行白名单校验防止软链接逃逸 |
| `backtrace`（挂载到 `panic`） | `lab5/xv6`（`traps` 分支 + 工作区改动） / `lab5/src` | `kernel/riscv.h` (`r_fp`), `kernel/printk.c` (`backtrace`, `panic`), `kernel/defs.h`, `user/bttest.c` | `bttest`、人为触发 `panic` | ✅ `grade-lab-traps` 95/95（`lab5/logs/grade.txt`） | 本仓库 `panic` 在 `kernel/printk.c`；移植时去掉 `lab5/xv6` 在 `sys_pause()` 中用于课堂演示的 `backtrace()` 调用，避免 `usertests`/`schedtest` 频繁 `pause` 刷屏，仅保留在 `panic()` 中调用 |
| `alarm`（`sigalarm` / `sigreturn`） | `lab5/xv6`（`traps` 分支 + 工作区改动） / `lab5/src` | `kernel/proc.h`, `kernel/proc.c` (`alarmreset`), `kernel/exec.c`, `kernel/sysproc.c`, `kernel/trap.c`, `kernel/syscall.h/.c`, `user/alarmtest.c`, `user/alarmextra.c`, `user/user.h`, `user/usys.pl` | `alarmtest`、`alarmextra` | ✅ `grade-lab-traps` 95/95（含 `alarmtest` test0–3 及 `usertests`） | `lab5/xv6` 将 `struct trapframe alarm_saved` 内嵌在 `struct proc` 中，无额外 `kalloc` 失败路径；`usertrap()` 中 alarm 计数与切换放在 `which_dev == 2` 分支内、`sched_clock()` **之前**；`trap.c` 的 `yield()` 保持为 `sched_clock()` |
| `vmprint` | `lab4/xv6`（`pgtbl` worktree + 工作区改动） | `kernel/vm.c` (`vmprint`, `vmprint_level`), `kernel/sysproc.c` (`sys_vmprint`), `kernel/stats.c` (`pgpte`), `kernel/defs.h`, `user/pgtbltest.c` | `pgtbltest`（`print_pgtbl` / `vmprint_test`） | ✅ `grade-lab-pgtbl` 46/46（`lab4/logs/grade.txt`） | 保持由系统调用 `vmprint()` 触发，不在默认启动打印；修正 `lab4/xv6/user/pgtbltest.c` 中测试时的笔误 `vmprrint()` → `vmprint()` |
| `pgaccess` | `lab4/xv6`（`pgtbl` worktree + 工作区改动） | `kernel/riscv.h` (`PTE_A`), `kernel/sysproc.c` (`sys_pgaccess`), `user/pgtbltest.c`, `user/pgtblextra.c` | `pgtbltest`、`pgtblextra` | ✅ `grade-lab-pgtbl` 46/46 + `pgtblextra` 1/1 | 含输出页写权限预校验（防止 `copyout` 懒分配副作用）、最多 256 页位图及 `sfence_vma()`；与本仓库 `copyout(pagetable, p->sz, ...)` 签名兼容 |
| `ugetpid`（USYSCALL 共享页） | `lab4/xv6`（`pgtbl` worktree + 工作区改动） | `kernel/memlayout.h` (`USYSCALL`, `struct usyscall`), `kernel/proc.h`, `kernel/proc.c`, `user/ulib.c` (`ugetpid`), `user/user.h` | `pgtbltest`、`pgtblextra` | ✅ `grade-lab-pgtbl` 46/46 + `pgtblextra` 1/1 | `USYSCALL = TRAPFRAME - PGSIZE`；需注意 `KSTACK(NPROC-1)` 与 `USYSCALL` 不重叠，同时限制用户 `sys_sbrk` 上限不超过 `USYSCALL`（原为 `TRAPFRAME`），并在 `proc_freepagetable` 解除映射、`freeproc` 释放物理页 |
| `superpages`（内核可配置 2 MiB 大页） | `lab4/xv6`（`pgtbl` worktree + 工作区改动） | `kernel/riscv.h` (`PTE_LEAF`, `SUPERPGSIZE`), `kernel/vm.c` (`walk`, `walk_super`, `mappages_super`, `kvmmap`), `kernel/stats.c` (`ksupernpte`), `Makefile` | `pgtbltest`（`ksuper_test`）、`pgtblextra` | ✅ `grade-lab-pgtbl` 46/46 | `lab4/xv6` 实现的是**内核页表** 2 MiB L1 superpage（`KERNBASE` 起始 128 MiB），不改变用户页和物理内存空闲链表结构，与用户态 COW 及 per-CPU `kalloc` 无冲突；通过宏（如 `CONFIG_SUPERPAGE`，默认开启，可 `make SUPERPAGE=0` 关闭）实现"可配置" |
| COW `fork` | `lab6/xv6`（`cow` 分支 + 工作区改动） / `lab6/submit` | `kernel/riscv.h` (`PTE_COW`), `kernel/kalloc.c` (`refs[]`, `kaddref`), `kernel/vm.c` (`uvmcopy`, `copyout`, `vmfault`), `kernel/trap.c`, `kernel/defs.h`, `user/cowtest.c`, `user/cowextra.c` | `cowtest`、`cowextra`、`usertests` | ✅ `grade-lab-cow` 130/130（`lab6/logs/grade.txt`） | `lab6/xv6` 已基于 `vmfault(pagetable, psz, va, read)` 统一处理 lazy alloc 与 COW；整合 per-CPU `kalloc` 后，物理页引用计数数组 `refs[]` 独立使用原子操作或专用锁管理（不并入 per-CPU 链表锁），避免跨 CPU `kfree`/`kaddref` 竞争或死锁 |
| per-CPU `kalloc` + 偷取 + 锁统计 | `lab7/第七周实验报告.pdf`（源码） + `xv6-labs-2026`（`origin/lock` 测试与统计框架） | `kernel/kalloc.c`, `kernel/spinlock.h/.c`, `kernel/stats.c`, `kernel/sprintf.c`, `kernel/file.h` (`STATS`), `kernel/main.c`, `user/init.c`, `user/statistics.c`, `user/kalloctest.c` | `kalloctest`、`usertests` | ✅ 报告记录 `kalloctest` test1–4 及 `usertests -q` 通过 | `kmem[NCPU]`（64B 对齐）+ 2 轮偷取（保留 `LOCAL_RESERVE=8`）；`spinlock` 统计字段 `n`/`nts` 与 `locks[]` 登记需同步覆盖调度框架新增的 `acquire_count()` 和 `tryacquire()`；与 COW 结合时注意 `refs[]` 原子计数与 `kfree` 仅在引用归零时入本 CPU 链表 |
| `RWSpinlock` 原语（防饿死） | `lab7/第七周实验报告.pdf`（源码） + `xv6-labs-2026`（`origin/lock` 测试框架） | `kernel/spinlock.h`, `kernel/spinlock.c`, `kernel/syscall.h/.c`, `user/rwlktest.c` | `rwlktest` | ✅ 报告记录 `rwlktest` 通过 | 写者优先原子读写锁（`readers` / `writers` / `writer` 三字段 + `__ATOMIC_SEQ_CST`）；有写者等待/活动时新读者撤回计数并自旋，防止写者饿死 |
| `RWSpinlock` 应用于 `itable.lock` | **已基于实验指导书与调度框架补全** | `kernel/fs.c` (`itable`, `iinit`, `iget`, `idup`, `iput`), `kernel/file.h`, `user/itablerwtest.c` | `rwlktest`、`itablerwtest`、`usertests`（`concreate`/`fourfiles` 等） | ✅（已替换 `itable.lock` 并通过并发读写测试） | 按 `AGENT.md` §4.5 与课件要求：先持读锁扫描 `itable`，命中时原子增 `ip->ref`；未命中则释放读锁、拿写锁后**重新扫描**再分配空槽；`iput` 当 `ref > 1` 时在读锁下用 CAS 递减，最后一次释放或回收时升级写锁，`idup` 在读锁下原子增 `ref` |
| 大文件（双级间接块） | `lab9/xv6`（`fs` 分支 + 工作区改动） / `lab9/src` | `kernel/fs.h` (`NDIRECT 11`, `NDOUBLE`, `MAXFILE 65803`), `kernel/file.h`, `kernel/fs.c` (`bmap`, `itrunc`), `kernel/param.h` (`FSSIZE`), `user/bigfile.c`, `user/lab9test.c` | `bigfile`、`lab9test`、`usertests` | ✅ `lab9-validation.txt` 全部通过 | 磁盘格式改变：`FSSIZE` 需从 4000 扩大到 200000（支持 65803 块测试），`mkfs/mkfs.c` 与 `kernel/fs.h` 同步并 `make clean` 重建 `fs.img` |
| `symlink`（含深度检测） | `lab9/xv6`（`fs` 分支 + 工作区改动） / `lab9/src` | `kernel/stat.h` (`T_SYMLINK`), `kernel/fcntl.h` (`O_NOFOLLOW`), `kernel/fs.c` (`namex_follow`, `namei_follow`, `nameiparent_follow`, `NSYMLINK 10`), `kernel/sysfile.c` (`createsymlink`, `sys_symlink`, `sys_open`), `kernel/syscall.h/.c`, `user/ln.c`, `user/symlinktest.c`, `user/lab9test.c` | `symlinktest`、`lab9test` | ✅ `lab9-validation.txt` 全部通过 | 迭代解析软链接（深度上限 10），不消耗内核栈；与 `sandbox` 路径白名单联动时需确认经软链接打开目标时的检查规则 |
| 调度框架 & 任务二（per-CPU MLFQ） | 本仓库 `integrate` 基线已有 | `kernel/sched*.c/.h`, `kernel/schedinfo.h`, `kernel/trap.c`, `kernel/proc.c`, `kernel/main.c` | `grade-lab-sched`（218 分） | ✅ 基线已有 | 整合过程中严禁破坏 `sched_clock`、`sched_make_runnable`、`sched_proc_init` 及 `p->lock -> rq_lock` 锁序 |

---

## 3. 缺口补全结论（按 `AGENT.md` 第 0.4 条）

经确认后，上述两项原始实验缺口已在整合过程中一并补全并通过回归验证：

1. **`sandbox` 路径白名单校验与防逃逸**：在原掩码拦截基础上补全了 `p->sandbox_path` 匹配、`sys_interpose` 二次收紧禁止放宽限制，以及路径系统调用与软链接解析后真实路径（`resolved[]`）的白名单检查，通过 `sbtest` 全部分项（`getpid`、`fork`、`escape`、`forkpath`、`symlink`）。
2. **`RWSpinlock` 接入 `itable.lock`**：将 `kernel/fs.c` 的 `itable.lock` 替换为写者优先 `struct rwspinlock`，实现 `iget`/`idup`/`iput` 并发读路径与双重检查写分配，并通过新增并发测试 `itablerwtest` 及 `usertests`。
