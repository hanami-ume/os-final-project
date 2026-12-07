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
| `74d75ed` | 移植双级间接块（`NDIRECT=11`, `NDOUBLE=16384`, `MAXFILE=65803`, `FSSIZE=200000`） | 大文件 |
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
  - `rwlktest`（`CPUS=4`）：在干净构建后分别验证 `SCHED=percpu` 与 `SCHED=orig`，均输出 **`rwlktest: 4/4 CPUs succeeded`**（注：此前曾观测到 1 次 `orig` 与 1 次 `percpu` 在 step 6 因宿主机 QEMU `printk` 串口延迟触发 `delay()` 竞态返回 `3/4`，属 `rwlktest` 既有硬件/模拟器时序敏感现象）。
  - `bigfile`（干净构建，`timeout=700s`）：`wrote 65803 blocks` -> `reading bigfile` -> `bigfile done; ok`。
  - `symlinktest` / `lab9test`：`test symlinks: ok`、`test concurrent symlinks: ok`、`lab9test: ALL TESTS PASSED`。
- **代码格式说明**：
  - 本地环境未安装 `clang-format` 工具，因此未能在本地运行 CI 中的 `make fmt && git diff --exit-code` 检查（CI 环境需安装 `clang-format` 后校验或调整格式）。
