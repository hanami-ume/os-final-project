// Tunable scheduler parameters. Each can be overridden on the make
// command line, e.g. make qemu SCHED=rr TIMESLICE=4 TICK_INTERVAL=100000.
// Policies export the values they use through getschedparams(), so tests
// never hard-code them.

#ifndef SCHED_PARAM_H
#define SCHED_PARAM_H

// Timer cycles per tick. QEMU's virt timer runs at 10 MHz, so the
// default of 1000000 is about a tenth of a second.
#ifndef TICK_INTERVAL
#define TICK_INTERVAL 1000000
#endif

// RR / priority time slice, in ticks.
#ifndef TIMESLICE
#define TIMESLICE 2
#endif

// Priority range: smaller value = higher priority.
#ifndef PRIO_MIN
#define PRIO_MIN 0
#endif
#ifndef PRIO_MAX
#define PRIO_MAX 19
#endif
#ifndef PRIO_DEFAULT
#define PRIO_DEFAULT 10
#endif

// Priority aging period in ticks (0 = off).
#ifndef AGING_INTERVAL
#define AGING_INTERVAL 10
#endif

// 1 = preemptive priority scheduling, 0 = non-preemptive.
#ifndef PREEMPT
#define PREEMPT 1
#endif

// MLFQ.
#ifndef MLFQ_LEVELS
#define MLFQ_LEVELS 4
#endif
#ifndef MLFQ_BOOST
#define MLFQ_BOOST 50 // ticks between boosts to level 0 (0 = never)
#endif
// Allotment of level k is MLFQ_SLICE0 << k ticks.
#ifndef MLFQ_SLICE0
#define MLFQ_SLICE0 1
#endif

// Per-cpu queues (percpu).
#ifndef PCPU_STEAL
#define PCPU_STEAL 1 // 1 = idle cpus steal work from other cpus
#endif
#ifndef PCPU_AFFINITY
#define PCPU_AFFINITY 1 // 1 = wake up on the last cpu, 0 = least loaded
#endif
#ifndef PCPU_POLL
#define PCPU_POLL (TICK_INTERVAL / 10) // idle polling, timer cycles; 0 = off
#endif

#endif
