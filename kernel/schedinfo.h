// Scheduler observation interface shared by the kernel and user programs.
//
// Tests depend only on the structures and system calls declared here
// (see doc/sched-api.md section 4). Policies must not change their meaning.

#ifndef SCHEDINFO_H
#define SCHEDINFO_H

#define SCHED_MAXLEVELS 8

// Per-process scheduling information, returned by getpinfo().
struct pinfo {
  int pid;
  int state; // same values as enum procstate in proc.h
  int prio;  // current (dynamic) priority, smaller is higher
  int base_prio;
  int level;         // MLFQ level, 0 is the highest
  int last_cpu;      // cpu it last ran on, -1 if never ran
  uint64 runticks;   // timer ticks spent RUNNING (on any cpu)
  uint64 waitticks;  // ticks spent RUNNABLE (global tick clock)
  uint64 nsched;     // times it was picked to run
  uint64 npreempt;   // times the cpu was taken away (timer/preemption)
  uint64 migrations; // consecutive runs on different cpus
  uint64 ctime;      // tick at creation
  uint64 first_run;  // tick of first run (valid if nsched > 0)
  char name[16];
};

// Per-cpu scheduling statistics, returned by getschedstat().
struct cpustat {
  uint64 picks;      // processes picked to run
  uint64 idle_ticks; // timer ticks with no process running
  uint64 busy_ticks; // timer ticks with a process running
  uint64 steals;     // processes obtained through policy->steal
  uint64 rq_spins;   // spin iterations waiting for run-queue locks
  uint64 preempts;   // involuntary switches (timer/preemption)
};

// Policy parameters, returned by getschedparams().
// Tests compute their expectations from these values instead of
// hard-coding them.
struct sched_params {
  char policy[16];
  int ncpu;          // cpus that are running the scheduler
  int tick_interval; // timer cycles per tick
  int timeslice;     // RR / priority time slice in ticks
  int nlevels;       // MLFQ levels (0 if not MLFQ)
  int level_slice[SCHED_MAXLEVELS];
  int boost_interval; // MLFQ priority boost period in ticks, 0 = none
  int aging_interval; // priority aging period in ticks, 0 = off
  int prio_min;       // highest priority value (numerically smallest)
  int prio_max;       // lowest priority value (numerically largest)
  int prio_default;
  int preemptive;  // 1 if a newly runnable higher-priority process
                   // preempts the running one at the next tick
  int percpu;      // 1 if each cpu has its own run queue
  int steal;       // 1 if idle cpus steal from other cpus' queues
  int wake_affine; // 1 if a woken process goes back to its last cpu
  int idle_poll;   // timer cycles an idle cpu polls for work before it
                   // sleeps until its next tick, 0 = never
};

// Trace event types.
#define EV_NEW     1  // became RUNNABLE for the first time (fork/userinit)
#define EV_RUN     2  // started running on cpu
#define EV_PREEMPT 3  // involuntarily gave up the cpu, still RUNNABLE
#define EV_YIELD   4  // voluntarily gave up the cpu, still RUNNABLE
#define EV_SLEEP   5  // went to sleep
#define EV_WAKE    6  // SLEEPING -> RUNNABLE (wakeup or kill)
#define EV_EXIT    7  // became ZOMBIE
#define EV_STEAL   8  // moved to cpu by work stealing; arg = victim cpu
#define EV_DEMOTE  9  // MLFQ level changed downwards; arg = new level
#define EV_BOOST   10 // MLFQ global boost; pid = 0
#define EV_PRIO    11 // priority changed; arg = new priority
#define EV_POLICY  12 // policy-defined event; arg is policy-defined

// "Stop" events end a run interval started by EV_RUN.
#define EV_IS_STOP(t)                                                          \
  ((t) == EV_PREEMPT || (t) == EV_YIELD || (t) == EV_SLEEP || (t) == EV_EXIT)

struct sched_event {
  uint64 tick; // global tick clock
  uint64 time; // fine-grained time (RISC-V time CSR)
  uint16 cpu;
  uint16 type;
  int pid;
  int arg;
  int pad;
};

// schedtrace_ctl() commands.
#define TRACE_OFF     0 // stop recording
#define TRACE_ON      1 // clear the buffer and start recording
#define TRACE_DROPPED 2 // return the number of events dropped (buffer full)

#endif
