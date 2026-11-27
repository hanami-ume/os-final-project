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

调度框架完成后（M1 起）：

```bash
make qemu SCHED=rr CPUS=1
make grade
```

## 进度

- [x] M0 初始化：导入上游 xv6-riscv，规划文档，基线 usertests 通过
- [ ] M1 调度框架 + 观测接口 + L0/L1 测试
- [ ] M2 RR
- [ ] M3 Priority
- [ ] M4 MLFQ
- [ ] M5 Per-CPU 队列
- [ ] M6 skeleton 与发布
