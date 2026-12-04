# WHU OS Final Project：xv6 进程调度 Lab

基于 [mit-pdos/xv6-riscv](https://github.com/mit-pdos/xv6-riscv) 与武汉大学《操作系统设计及实践》实验八（进程调度），构建一个**可插拔调度框架 + 多种调度策略 + 统一评测框架**的调度 lab。

- 上游基线：`mit-pdos/xv6-riscv` @ `fa2ddcb7`（2026-11-05）
- 上游原始说明见 [`README`](README)

## 文档

| 文档 | 内容 |
|---|---|
| [doc/PLAN.md](doc/PLAN.md) | 项目规划：范围、里程碑、分工、风险 |
| [doc/lab8-requirements.md](doc/lab8-requirements.md) | Lab 8 课件要求梳理 |
| [doc/sched-api.md](doc/sched-api.md) | 调度框架接口与加锁约定（草案） |
| [doc/testing.md](doc/testing.md) | 测试设计与评分方案 |
| [doc/policies.md](doc/policies.md) | 各调度策略的设计说明 |
| [doc/tools.md](doc/tools.md) | 调度可视化与策略对比工具 |
| [doc/lab10-task2.md](doc/lab10-task2.md) | OS Lab 10 任务 2 方案 A（每 CPU MLFQ）：要求与实现、测试对照，验收演示 |

## 环境

Ubuntu / Debian：

```bash
sudo apt-get install -y gcc-riscv64-linux-gnu qemu-system-misc
```

## 构建与运行

```bash
make qemu            # 启动 xv6（Ctrl-a x 退出）
make qemu CPUS=1     # 单核
./test-xv6.py -q usertests   # 回归测试
```

选择调度策略、运行测试：

```bash
make qemu SCHED=rr CPUS=1        # SCHED 选择 kernel/sched_<name>.c；参数见 kernel/sched_param.h
                                 # 不区分大小写，别名：PR=prio，MC=percpu
# 在 xv6 中：
#   schedinfo                    调度参数、每 CPU 统计、进程表
#   schedviz [cpu|io|mixed|forkburst|prio]   跑负载并打印调度时间线
#   schedtest                    L1 不变量测试
#   rrtest                       RR 策略测试（SCHED=rr CPUS=1）
#   prtest                       优先级策略测试（SCHED=prio CPUS=1，可加 PREEMPT=0 / AGING_INTERVAL=0）
#   mlfqtest                     MLFQ 测试（SCHED=mlfq 或 percpu，CPUS=1）
#   smptest                      多核测试（CPUS=3；SCHED=percpu 时全部适用）
./grade-lab-sched                # 一键评分（make grade）
./grade-lab-sched --usertests    # 同时跑上游回归测试
tools/sched-compare              # 各策略在同样负载下的对比表
tools/sched-viz.py -r "SCHED=rr CPUS=3" -c "schedviz -d mixed"   # HTML 甘特图
```

写一个新策略：见 [doc/sched-api.md §7](doc/sched-api.md)。

## 进度

- [x] M0 初始化：导入上游 xv6-riscv，规划文档，基线 usertests 通过
- [x] M1 调度框架 + 观测接口 + L0/L1 测试 + 评分脚本
- [x] M2 RR（全局 FIFO 队列 + 固定时间片）
- [x] M2.5 可视化与对比工具（`schedviz`、`sched-compare`、`sched-viz.py`、测试失败时打印时间线）
- [x] M3 Priority（20 级队列 + 位图；抢占/非抢占；aging）
- [x] M4 MLFQ（4 层，配额 1/2/4/8，跨睡眠累计防刷级，周期 boost）
- [x] M5 Per-CPU MLFQ（每 CPU 4 层队列 + 独立锁；fork 放到最空闲的 CPU，唤醒回到上次的 CPU，空闲时偷取最高层进程）—— 即 OS Lab 10 任务 2 方案 A，见 [doc/lab10-task2.md](doc/lab10-task2.md)
- [ ] M6 skeleton 与发布
