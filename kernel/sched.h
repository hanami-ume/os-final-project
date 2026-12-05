// Pluggable scheduler framework. See doc/sched-api.md.
//
// The framework (sched_core.c) owns the mechanism: the scheduler loop,
// state transitions, timer hooks, accounting, tracing and the observation
// system calls. A policy (sched_<name>.c) only decides which RUNNABLE
// process runs next, by implementing struct sched_policy.
//
// Lock order (the only one allowed):
//
//     p->lock  ->  run-queue lock(s)
//
// Never acquire a p->lock while holding a run-queue lock.
// Hold at most one run-queue lock at a time.

#ifndef SCHED_H
#define SCHED_H

#include "schedinfo.h"

struct proc;
struct spinlock;

// Why a process is being enqueued.
#define ENQ_NEW     1 // userinit / fork: first time RUNNABLE
#define ENQ_WAKEUP  2 // wakeup / kill: SLEEPING -> RUNNABLE
#define ENQ_PREEMPT 3 // time slice used up or preempted
#define ENQ_YIELD   4 // voluntary yield

struct sched_policy {
  const char *name;

  // Called once on cpu 0 before the first process is created.
  void (*init)(void);

  // Optional. Initialize policy fields of a new process. parent is 0 for
  // the first process. The framework has already set prio/base_prio to
  // params.prio_default, level to 0 and slice_left to params.timeslice.
  // Called with p->lock held.
  void (*proc_init)(struct proc *p, struct proc *parent);

  // p just became RUNNABLE. Called with p->lock held.
  void (*enqueue)(struct proc *p, int flags);

  // Optional. Remove p from the run queue (p is RUNNABLE).
  // Called with p->lock held.
  void (*dequeue)(struct proc *p);

  // Choose the next process for cpu and remove it from the run queue.
  // Called with no p->lock held. Return 0 if nothing is runnable.
  // The framework then acquires p->lock and re-checks that p is RUNNABLE.
  struct proc *(*pick_next)(int cpu);

  // Timer tick on the current cpu while cur is running.
  // Called with cur->lock held. Return 1 to make cur give up the cpu.
  int (*tick)(struct proc *cur);

  // Optional. newp just became RUNNABLE; return 1 if it should preempt
  // cur, which is running on some cpu. Called with newp->lock held; cur's
  // fields may be read without its lock (a slightly stale value is fine).
  // Preemption takes effect at that cpu's next tick (no IPIs in xv6).
  int (*should_preempt)(struct proc *cur, struct proc *newp);

  // Optional. Called on cpu 0 once per tick with no locks held
  // (aging, MLFQ boost, ...).
  void (*periodic)(uint64 now);

  // Optional. Called when pick_next returned 0: take a process from
  // another cpu's queue, and store that cpu in *victim (it is traced as
  // the EV_STEAL argument). Same rules as pick_next.
  struct proc *(*steal)(int thief_cpu, int *victim);

  // Optional. Called when there is still nothing to run, before the cpu
  // sleeps in wfi until its next interrupt. Return 1 if work may have
  // appeared (the scheduler then looks again), 0 to sleep. Called with
  // interrupts off; may turn them on while it waits, but must return with
  // them off. Lets a policy poll briefly instead of sleeping, since there
  // are no IPIs to wake a sleeping cpu when work arrives.
  int (*idle)(int cpu);

  // Optional. Set p's priority. Called with p->lock held.
  // Return 0 on success, -1 if prio is invalid.
  int (*setprio)(struct proc *p, int prio);

  // Fill in policy-specific parameters. policy, ncpu and tick_interval
  // are filled in by the framework; everything else starts at 0.
  void (*params)(struct sched_params *out);
};

// Policy-owned per-process fields, protected by p->lock.
// The framework initializes them; it never interprets them except to
// report prio/base_prio/level through getpinfo().
struct sched_entity {
  int prio;      // current priority, smaller is higher
  int base_prio; // static priority
  int level;     // MLFQ level, 0 is the highest
  int slice_left;
  int cpu_hint; // preferred cpu, -1 if none
  int on_rq;    // in a run queue?
  struct proc *rq_next;
  struct proc *rq_prev;
  uint64 priv[4]; // anything else
};

// Framework-owned accounting, protected by p->lock.
struct sched_acct {
  int last_cpu;
  uint64 runticks;
  uint64 waitticks;
  uint64 nsched;
  uint64 npreempt;
  uint64 migrations;
  uint64 ctime;
  uint64 first_run;
  uint64 rq_since; // tick when it last became RUNNABLE
};

// The selected policy (Makefile: SCHED=<name> -> sched_<name>).
extern struct sched_policy *cur_policy;

// Framework functions (sched_core.c).
void sched_init(void);
void sched_cpu_online(void);
void sched_proc_init(struct proc *p, struct proc *parent);
void sched_make_runnable(struct proc *p, int flags);
void sched_yield(int flags);
void sched_clock(void);
void sched_periodic(uint64 now);
void sched_trace(int type, struct proc *p, int arg);
void rq_lock(struct spinlock *lk);
void rq_unlock(struct spinlock *lk);
int rq_trylock(struct spinlock *lk);
int sched_ncpu(void);
void sched_get_params(struct sched_params *out);

#endif
