# 目录结构与模块划分（layout.md）

本仓库保持 xv6 原生的扁平目录树（`kernel/`、`user/`、`mkfs/`、`tools/`、`doc/`），以保障 `Makefile`、`grade-lab-sched` 和 `tools/mkskeleton` 正常工作，并通过文件名与本文档明确内核各功能模块的划分。

---

## 1. 顶层目录

| 目录 | 作用 |
|---|---|
| `kernel/` | xv6 内核源码（启动、调度、系统调用、Trap、内存、锁、设备、文件系统） |
| `user/` | 用户态库、系统工具及各实验/调度回归测试程序 |
| `mkfs/` | 宿主端磁盘镜像构造工具 `mkfs`（与 `kernel/fs.h`、`kernel/param.h` 共享布局定义） |
| `tools/` | 调度辅助工具（`xv6run.py`、`sched-viz.py`、`sched-compare`、`mkskeleton`） |
| `doc/` | 项目设计文档、测试说明及任务一整合文档（`doc/integrate/`） |
| 根目录脚本 | `grade-lab-sched`（任务二调度评分）、`grade-lab-integrate`（任务一测试程序评分）、`test-xv6.py`（usertests / crash） |

---

## 2. 内核模块划分（`kernel/`）

| 模块 | 文件 | 职责与核心内容 |
|---|---|---|
| 启动与全局配置 | `entry.S`, `start.c`, `main.c`, `param.h`, `types.h`, `defs.h`, `kernel.ld` | 多核引导、初始化顺序（`statsinit` → `kinit` → `kvminit` → `iinit` → `sched_init` → `userinit`）、内核参数（`FSSIZE=200000`） |
| 进程与调度框架（任务二） | `proc.h`, `proc.c`, `swtch.S`, `sched.h`, `schedinfo.h`, `sched_param.h`, `sched_core.c`, `sched_orig.c`, `sched_rr.c`, `sched_prio.c`, `sched_mlfq.c`, `sched_percpu.c` | 进程生命周期、上下文切换、`cpupin` CPU 绑定支持、可插拔调度框架及每 CPU MLFQ（方案 A） |
| 系统调用增强与沙箱 | `syscall.h`, `syscall.c`, `sysproc.c`, `sysinfo.h` | 系统调用分发、`trace`（`trace_mask`）、`sysinfo`（`freemem`/`nproc`）、`sandbox`（`interpose` 掩码 + 防逃逸 + 路径白名单） |
| Trap、中断与调试 | `trap.c`, `trampoline.S`, `kernelvec.S`, `plic.c`, `console.c`, `uart.c`, `printk.c`, `riscv.h` | `usertrap`/`kerneltrap` 时钟钩子、`sigalarm`/`sigreturn` 定时器、栈帧回溯 `backtrace()`（挂载至 `panic()`） |
| 虚拟内存与统计 | `vm.c`, `vm.h`, `memlayout.h`, `elf.h`, `exec.c`, `stats.c` | Sv39 页表管理、可配置内核 2 MiB Superpages（`CONFIG_SUPERPAGE`）、`vmprint`、`pgaccess`、`USYSCALL` 共享页（`ugetpid`）、COW 写时复制缺页处理、`statistics` 设备 |
| 物理内存分配器 | `kalloc.c` | Per-CPU 独立空闲链表 `kmem[NCPU]`（64B 对齐）+ 两阶段跨核偷取、原子物理页引用计数数组 `refs[]`（COW）、全核空闲页统计 `freemem()` |
| 同步原语与锁统计 | `spinlock.h`, `spinlock.c`, `sleeplock.h`, `sleeplock.c`, `sprintf.c` | 自旋锁竞争统计（`n`/`nts` 覆盖 `acquire`/`acquire_count`/`tryacquire`）、写者优先读写自旋锁 `rwspinlock`（防饿死）及 `rwlktest` 内核测试 |
| 文件系统与块设备 | `fs.h`, `fs.c`, `file.h`, `file.c`, `sysfile.c`, `bio.c`, `log.c`, `pipe.c`, `virtio.h`, `virtio_disk.c`, `stat.h`, `fcntl.h`, `string.c` | `itable.lock` 读写锁改造、双级间接块（最大 65803 块）、`symlink` 迭代解析与环路检测（`NSYMLINK=10`）、`O_NOFOLLOW` 及解析后路径沙箱校验 |

---

## 3. 用户态程序（`user/`）

| 类别 | 程序 | 说明 |
|---|---|---|
| 基础系统与库 | `init.c`, `sh.c`, `cat.c`, `echo.c`, `grep.c`, `kill.c`, `ln.c`, `ls.c`, `mkdir.c`, `rm.c`, `wc.c`, `sync.c`, `ulib.c`, `printf.c`, `umalloc.c`, `usys.pl` | 基础 shell/命令（`init` 创建 `statistics` 设备，`ln -s` 支持软链接，`ulib` 实现 `ugetpid`、`statistics`） |
| 调度测试（任务二） | `schedtest.c`, `schedinfo.c`, `rrtest.c`, `schedviz.c`, `prtest.c`, `mlfqtest.c`, `smptest.c`, `schedlib.c`, `schedreport.c` | L1/L2/L3 调度测试与可视化 |
| 任务一集成测试（`LAB_TEST_PROGS`） | `trace.c`, `sysinfotest.c`, `sandbox.c`, `sbtest.c`, `bttest.c`, `alarmtest.c`, `alarmextra.c`, `pgtbltest.c`, `pgtblextra.c`, `kalloctest.c`, `stats.c`, `cowtest.c`, `cowextra.c`, `rwlktest.c`, `itablerwtest.c`, `bigfile.c`, `symlinktest.c`, `lab9test.c` | 对应任务一各项功能的单元测试、边界测试与并发回归测试 |
| 上游回归 | `usertests.c`, `forktest.c`, `grind.c`, `stressfs.c`, `logstress.c`, `forphan.c`, `dorphan.c`, `zombie.c` | xv6 上游正确性与日志崩溃恢复测试 |
