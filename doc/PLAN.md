# Final Project 规划：WHU Process Scheduling Lab

## 1. 项目定位

以 WHU OS Lab 8（进程调度）为基础，参照 MIT 6.1810 lab 的组织方式，做成一个**完整、可评测的调度 lab**：

1. **参考实现**：在 xv6-riscv 上实现 RR、Priority（静态/动态、抢占/非抢占、aging）、MLFQ、Per-CPU 就绪队列（负载均衡 + 处理器亲和性 + 队列锁）。
2. **统一调度框架**：机制（trap 钩子、上下文切换、记账、trace、系统调用、加锁约定）由框架负责，策略（队列结构与选择算法）以回调形式插入。不同同学的队列写法可以不同，但都通过同一套接口被观测和评测。
3. **测试与评测**：参照 MIT lab 的测试哲学，构造与实现无关、结果稳定的测试，以及一键评分脚本 `make grade`。
4. **Lab 发布形态**：参考实现分支 + 挖空的 skeleton 分支 + 文档，其他同学可以拿 skeleton 独立完成并用同一套评测打分。

相关文档：

| 文档 | 内容 |
|---|---|
| [`lab8-requirements.md`](lab8-requirements.md) | 课件要求梳理 |
| [`sched-api.md`](sched-api.md) | 调度框架接口、加锁约定、观测接口（**框架的契约**） |
| [`testing.md`](testing.md) | 测试设计哲学、测试分层、每个测试的通过判据、评分脚本 |
| [`policies.md`](policies.md) | 各调度策略的设计、与课件要求的对应、测试有效性验证 |
| [`tools.md`](tools.md) | 调度可视化与策略对比工具 |

## 2. 范围

### 必须完成（MVP）

- [x] 调度框架 `sched_core.c` + 策略接口 `struct sched_policy`
- [x] 观测接口：`getpinfo` / `getschedstat` / `schedtrace` / `getschedparams` / `setpriority` / `getpriority`
- [ ] 策略：`orig`（原版 xv6 行为，作为基线）✅、`rr` ✅、`prio` ✅、`mlfq` ✅
- [x] 编译开关：`make qemu SCHED=orig|rr|prio|mlfq|percpu CPUS=n`
- [ ] 用户态测试库 `schedlib` ✅ + L0 ✅ / L1 ✅ / L2 测试（RR ✅、Priority ✅、MLFQ ✅）
- [x] 评分脚本 `make grade`（基于 Python，仿 MIT gradelib）
- [x] 上游 `usertests` 在所有策略下保持通过（`orig` ✅、`rr` ✅、`prio` ✅、`mlfq` ✅、`percpu` ✅，`CPUS=1` 和 `CPUS=3`）

### 应该完成

- [x] 策略 `percpu`：每 CPU MLFQ 就绪队列 + work stealing + 唤醒亲和性（同时满足 OS Lab 10 任务 2 方案 A，见 [`lab10-task2.md`](lab10-task2.md)）
- [x] L3 多核测试 `smptest`（负载均衡、工作守恒、偷取顺序、亲和性、本核抢占、多核 boost、fork 延迟、空闲轮询、锁竞争数据、压力测试）
- [x] skeleton 分支与 lab 讲义（handout）：`tools/mkskeleton`、[`handout.md`](handout.md)

### 可选扩展（时间允许）

- [ ] 优先级反转演示 + 优先级继承（需要可睡眠锁的 owner 记录）
- [ ] MLFQ 显式队列版本 vs 虚拟队列版本的对比
- [x] 不同策略在同一负载下的响应时间/周转时间对比报告：[`compare.md`](compare.md)

### 明确不做

- 用户级线程、实时调度（EDF 等）、CFS 红黑树。
- IPI（跨核即时抢占）。xv6 没有 IPI，抢占粒度统一为"下一个 tick"，在文档中说明。

## 3. 里程碑

每个里程碑结束时：`main` 上可编译，`usertests -q` 通过，对应测试全部通过。

| 里程碑 | 内容 | 产出 | 完成标准 |
|---|---|---|---|
| **M0 初始化** | 导入上游 xv6-riscv，规划文档 | 本仓库 `main` | 上游可编译、usertests 通过 ✅ |
| **M1 框架** ✅ | `sched.h` 接口；`sched_core.c` 接管 `scheduler()`/`yield()`/`wakeup()`/`fork` 等入队点；记账；trace；观测系统调用；`orig` 策略；`schedlib`；L0/L1 测试；`grade-lab-sched` 骨架 | 可插拔调度框架 | `SCHED=orig` 下行为与上游一致，usertests 通过，L1 不变量测试通过 |
| **M2 RR** ✅ | `sched_rr.c` + `rrtest` | RR 策略 | 单 CPU 下公平性与时间片长度测试通过；**根据实现体验修订接口（接口冻结点）** |
| **M2.5 工具** ✅ | `schedreport` 分析库；`schedviz`（时间线、进程表、CPU 表）；测试失败时自动打印时间线；`tools/sched-compare`、`tools/sched-viz.py`；`SCHED` 别名 | 可视化与对比工具 | 不改内核和接口；orig、rr 下可用 |
| **M3 Priority** ✅ | `sched_prio.c`：静态/动态、抢占/非抢占（编译选项）、aging；`prtest` | 优先级策略 | 抢占、饥饿/aging 测试通过 |
| **M4 MLFQ** ✅ | `sched_mlfq.c`（显式队列：每层一个 FIFO；虚拟队列版本见可选扩展）；`mlfqtest` | MLFQ 策略 | 降级、I/O 保级、boost、防刷级测试通过；多 CPU 下 L1 通过 |
| **M5 Per-CPU** ✅ | `sched_percpu.c`：每 CPU 的 MLFQ（Lab 10 任务 2 方案 A）+ 独立锁、work stealing、唤醒亲和性、空闲轮询；`smptest` | 多核调度 | `CPUS=3` 下 L1 + L3 通过，压力测试无死锁、无丢进程 |
| **M6 发布** ✅ | skeleton 分支、handout、评分脚本完善、对比报告 | lab 发布包 | 一位未参与框架开发的同学按 skeleton 独立实现某个策略并通过评测（已用第二套实现在 skeleton 上验证全部 4 个策略，见 `policies.md`；真人验证待做） |

建议节奏（可按实际调整）：M1 是关键路径，接口在 M2 结束时冻结，之后 M3/M4/M5 可以并行。

```
M0 ─▶ M1 ─▶ M2 ─┬─▶ M3 ─┐
                ├─▶ M4 ─┼─▶ M6
                └─▶ M5 ─┘
```

## 4. 分工建议

| 角色 | 负责 | 说明 |
|---|---|---|
| 框架负责人 | M1、`sched-api.md`、接口评审 | 接口和加锁约定的最终决定者；评审所有触及 `sched_core.c` 的改动 |
| 测试负责人 | `schedlib`、各层测试、`grade-lab-sched`、`testing.md` | **测试只依赖观测接口**，不读策略内部数据 |
| 策略实现 A | RR、Priority | |
| 策略实现 B | MLFQ | |
| 策略实现 C | Per-CPU | 风险最高，尽早开始读代码、写 L1 压力测试 |

测试和策略最好由不同的人写，避免测试迁就实现。

## 5. 仓库与分支约定

```
kernel/sched.h            调度接口 + 加锁约定
kernel/sched_core.c       框架
kernel/sched_orig.c       原版行为（基线）
kernel/sched_rr.c
kernel/sched_prio.c
kernel/sched_mlfq.c
kernel/sched_percpu.c
user/schedlib.[ch]        测试库
user/schedreport.[ch]     trace 分析与报告（schedviz、测试失败输出）
user/schedviz.c           调度可视化
tools/                    宿主机工具（sched-compare、sched-viz.py、xv6run.py）
user/schedtest.c          L1 不变量
user/rrtest.c  user/prtest.c  user/mlfqtest.c  user/smptest.c
grade-lab-sched           评分脚本
doc/                      规划与文档
```

- `main`：始终可编译、可通过已完成里程碑的测试。只通过 PR 合入。
- 功能分支：`m1-framework`、`m2-rr`、`m3-prio` ……一个里程碑一个分支。
- `skeleton`（M6）：从参考实现生成，策略文件只留 TODO。
- 合并前检查：`make fmt`（上游 CI 已带 clang-format 检查）、`./test-xv6.py -q usertests`、`make grade`。

## 6. 风险与对策

| 风险 | 影响 | 对策 |
|---|---|---|
| 测试结果不稳定（QEMU 时序不确定） | 评测不可信 | 以内核 tick 记账为准，不用墙上时间；语义测试固定 `CPUS=1`；阈值留余量；必要时重复取多数；可选 QEMU `-icount` |
| 接口设计反复 | 后续策略全部返工 | M2 用 RR 验证接口后冻结；之后改接口需框架负责人评审 |
| Per-CPU 的并发 bug（死锁、丢进程、双核同跑） | 难复现，拖进度 | 先写 L1 不变量和压力测试；队列锁"任何时刻最多持有一把"；trace 辅助定位 |
| 锁顺序与课件不一致 | 答辩被追问 | 在 `sched-api.md` 中写明选择理由（见该文档 §3） |
| 上游 xv6 与课件/xv6 book 不一致 | 理解偏差 | 以代码为准，差异记录在 `lab8-requirements.md` §5 |
| 默认 tick ≈ 100ms，测试很慢 | 评测耗时长 | 框架提供 `TICK_INTERVAL` 参数，测试可用较小的 tick |

## 7. 交付物

1. 源码：框架 + 5 个策略 + 测试 + 评分脚本。
2. 文档：接口文档、测试文档、lab handout。
3. 报告：设计说明、课件思考题解答、策略对比实验数据。
4. 演示：`make grade` 全部通过；多策略对比演示。
