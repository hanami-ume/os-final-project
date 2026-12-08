# 系统调用总表（syscalls.md）

本仓库在 `mit-pdos/xv6-riscv` 上游（1–22）与调度框架（23–29）的基础上，按整合顺序从 30 开始分配任务一新增系统调用编号，所有编号定义见 [`kernel/syscall.h`](../../kernel/syscall.h)，分发与名称表见 [`kernel/syscall.c`](../../kernel/syscall.c)。

---

## 1. 上游系统调用（1–22）

| 编号 | 名称 | 用户态原型 | 说明 |
|---|---|---|---|
| 1 | `fork` | `int fork(void);` | 创建子进程 |
| 2 | `exit` | `int exit(int);` | 终止当前进程 |
| 3 | `wait` | `int wait(int *);` | 回收子进程 |
| 4 | `pipe` | `int pipe(int *);` | 创建管道 |
| 5 | `read` | `int read(int, void *, int);` | 读文件描述符 |
| 6 | `kill` | `int kill(int);` | 标记终止进程 |
| 7 | `exec` | `int exec(const char *, char **);` | 加载执行可执行文件 |
| 8 | `fstat` | `int fstat(int fd, struct stat *);` | 获取文件状态 |
| 9 | `chdir` | `int chdir(const char *);` | 切换当前工作目录 |
| 10 | `dup` | `int dup(int);` | 复制文件描述符 |
| 11 | `getpid` | `int getpid(void);` | 获取当前进程 PID（另有共享页 `ugetpid()` 无需系统调用） |
| 12 | `sbrk` | `char *sys_sbrk(int, int);` | 扩展/收缩用户堆（`sbrk`/`sbrklazy`） |
| 13 | `pause` | `int pause(int);` | 睡眠指定 tick 数 |
| 14 | `uptime` | `int uptime(void);` | 查询系统运行 tick 数 |
| 15 | `open` | `int open(const char *, int);` | 打开/创建文件（支持 `O_NOFOLLOW`） |
| 16 | `write` | `int write(int, const void *, int);` | 写文件描述符 |
| 17 | `mknod` | `int mknod(const char *, short, short);` | 创建设备节点 |
| 18 | `unlink` | `int unlink(const char *);` | 删除目录项 |
| 19 | `link` | `int link(const char *, const char *);` | 创建硬链接 |
| 20 | `mkdir` | `int mkdir(const char *);` | 创建目录 |
| 21 | `close` | `int close(int);` | 关闭文件描述符 |
| 22 | `sync` | `int sync(void);` | 刷新日志与磁盘 |

---

## 2. 调度框架系统调用（23–29，任务二）

| 编号 | 名称 | 用户态原型 | 来源 | 测试程序 |
|---|---|---|---|---|
| 23 | `getpinfo` | `int getpinfo(int pid, struct pinfo *, int n);` | `sched_core.c` | `schedtest`, `schedinfo` |
| 24 | `getschedstat` | `int getschedstat(struct cpustat *, int n);` | `sched_core.c` | `schedtest`, `smptest` |
| 25 | `getschedparams` | `int getschedparams(struct sched_params *);` | `sched_core.c` | `schedtest`, `rrtest`, `prtest`, `mlfqtest`, `smptest` |
| 26 | `schedtrace` | `int schedtrace(struct sched_event *, int n);` | `sched_core.c` | `schedtest`, `schedviz`, `rrtest`, `prtest`, `mlfqtest`, `smptest` |
| 27 | `schedtrace_ctl` | `int schedtrace_ctl(int cmd);` | `sched_core.c` | 同上 |
| 28 | `setpriority` | `int setpriority(int pid, int prio);` | `sched_core.c` | `prtest`, `schedtest` |
| 29 | `getpriority` | `int getpriority(int pid);` | `sched_core.c` | `prtest`, `schedtest` |

---

## 3. 任务一新增系统调用（30–42）

| 编号 | 名称 | 用户态原型 | 来源 Lab | 实现位置 | 测试程序 |
|---|---|---|---|---|---|
| 30 | `trace` | `int trace(uint64);`（64 位掩码，`trace 0x20000000000 …` 可跟踪 41 号 symlink） | `lab3` / `xv6-labs-2026` (`syscall`) | `kernel/sysproc.c`, `kernel/syscall.c` | `trace` |
| 31 | `sysinfo` | `int sysinfo(struct sysinfo *);` | `lab3` / `xv6-labs-2026` (`syscall`) | `kernel/sysproc.c`, `kernel/kalloc.c`, `kernel/proc.c` | `sysinfotest` |
| 32 | `interpose` | `int interpose(uint64 mask, const char *path);`（64 位掩码：第 n 位屏蔽 n 号调用，30–42 也能屏蔽） | `lab3`（掩码）+ 补全（白名单/防逃逸/软链接解析） | `kernel/sysproc.c`, `kernel/syscall.c`, `kernel/sysfile.c`, `kernel/fs.c` | `sandbox`, `sbtest` |
| 33 | `sigalarm` | `int sigalarm(int, void (*handler)());` | `lab5` (`traps`) | `kernel/sysproc.c`, `kernel/trap.c`, `kernel/proc.c` | `alarmtest`, `alarmextra` |
| 34 | `sigreturn` | `int sigreturn(void);` | `lab5` (`traps`) | `kernel/sysproc.c`, `kernel/proc.c` | `alarmtest`, `alarmextra` |
| 35 | `vmprint` | `int vmprint(void);` | `lab4` (`pgtbl`) | `kernel/sysproc.c`, `kernel/vm.c` | `pgtbltest` |
| 36 | `pgaccess` | `int pgaccess(void *base, int len, void *mask);` | `lab4` (`pgtbl`) | `kernel/sysproc.c` | `pgtbltest`, `pgtblextra` |
| 37 | `pgpte` | `uint64 pgpte(void *);` | `lab4` (`pgtbl`) | `kernel/stats.c` | `pgtbltest`, `pgtblextra` |
| 38 | `ksupernpte` | `int ksupernpte(uint64 *, uint64 *);` | `lab4` (`pgtbl`) | `kernel/stats.c` | `pgtbltest`, `pgtblextra` |
| 39 | `cpupin` | `int cpupin(int);` | `xv6-labs-2026` (`lock`) | `kernel/sysproc.c`, `kernel/sched_core.c`（全局队列策略的兜底）, `kernel/sched_orig.c`, `kernel/sched_percpu.c` | `kalloctest` |
| 40 | `rwlktest` | `int rwlktest(int);` | `xv6-labs-2026` (`lock`) | `kernel/spinlock.c` | `rwlktest` |
| 41 | `symlink` | `int symlink(const char *, const char *);` | `lab9` (`fs`) | `kernel/sysfile.c`, `kernel/fs.c` | `symlinktest`, `lab9test`, `ln` |
| 42 | `kbacktrace` | `int kbacktrace(int);` | 整合时新增（traps lab 的 bttest 原本依赖 `sys_sleep` 中调用 `backtrace()`） | `kernel/sysproc.c`, `kernel/printk.c` | `bttest`（`kbacktrace(0)` 打印回溯并返回帧数；`kbacktrace(1)` 仅在 `make PANICTEST=1` 时故意 panic） |

> 注：`ugetpid()` 不占用系统调用号，它直接读取内核通过 `USYSCALL`（`TRAPFRAME - PGSIZE`）只读映射给用户态的 `struct usyscall` 共享页（见 `user/ulib.c`、`kernel/proc.c`）。
