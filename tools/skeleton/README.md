# xv6 进程调度 Lab

基于 [mit-pdos/xv6-riscv](https://github.com/mit-pdos/xv6-riscv) 与武汉大学《操作系统设计及实践》实验八（进程调度）、实验十任务 2 方案 A。

**从 [`doc/handout.md`](doc/handout.md) 开始。**

```bash
sudo apt-get install -y gcc-riscv64-linux-gnu qemu-system-misc   # Ubuntu / Debian
make qemu                      # 原版调度（SCHED=orig），Ctrl-a x 退出
make qemu SCHED=rr CPUS=1      # 你的 RR
./grade-lab-sched -p rr        # 评分
```

| 文件 | 内容 |
|---|---|
| `kernel/sched_rr.c`、`sched_prio.c`、`sched_mlfq.c`、`sched_percpu.c` | **你要实现的 4 个策略**（存根，含规则说明和 TODO） |
| `kernel/sched.h`、`kernel/sched_core.c` | 调度框架（不要修改） |
| `kernel/sched_orig.c` | 原版 xv6 调度，一个完整的策略示例 |
| `kernel/sched_param.h` | 可调参数（`make qemu TIMESLICE=4` 等） |
| `user/schedtest.c`、`rrtest.c`、`prtest.c`、`mlfqtest.c`、`smptest.c` | 测试 |
| `user/schedviz.c` | 调度可视化 |
| `grade-lab-sched` | 评分脚本 |

| 文档 | 内容 |
|---|---|
| [doc/handout.md](doc/handout.md) | 实验讲义：任务、评分、报告要求 |
| [doc/sched-api.md](doc/sched-api.md) | 调度框架接口与加锁约定 |
| [doc/testing.md](doc/testing.md) | 每个测试的判据 |
| [doc/tools.md](doc/tools.md) | `schedviz` 与策略对比工具 |
| [doc/lab8-requirements.md](doc/lab8-requirements.md) | 实验八课件要求梳理 |

上游 xv6 的原始说明见 [`README`](README)。
