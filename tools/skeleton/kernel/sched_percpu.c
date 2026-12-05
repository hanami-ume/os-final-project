// Policy "percpu": per-cpu multi-level feedback queues with work stealing
// and wakeup affinity (OS Lab 10, task 2, option A).
//
// TODO (handout task 4). Each cpu has its own MLFQ, MLFQ_LEVELS levels
// (default 4), with its own lock. Inside one cpu the rules are those of
// the "mlfq" policy (task 3); with CPUS=1 this policy must pass mlfqtest.
//
//   1. A higher level runs before a lower one; a process that becomes
//      RUNNABLE in this cpu's queue at a higher level than the process
//      running on THIS cpu preempts it at the next tick. It never
//      preempts a process on another cpu.
//   2. Processes at the same level take turns (round robin).
//   3. A new process starts at level 0.
//   4. Level k has an allotment of MLFQ_SLICE0 << k ticks; sleeping does
//      not refill it. At the lowest level, the end of an allotment gives
//      up the cpu only if another process of that level or higher waits on
//      this cpu (smp_local_preempt counts needless preemptions).
//   5. Every MLFQ_BOOST ticks, every process on every cpu moves back to
//      level 0.
//
// Trace demotions (EV_DEMOTE) and boosts (EV_BOOST) as in "mlfq".
//
// Across cpus:
//
//   - Placement. A new process goes to the least-loaded cpu (queued
//     processes + the running one). A woken process goes back to the cpu
//     it last ran on, p->acct.last_cpu (cache affinity, PCPU_AFFINITY=1),
//     or to the least-loaded cpu (PCPU_AFFINITY=0). A preempted or
//     yielding process stays on the current cpu.
//   - Work stealing (PCPU_STEAL=1). When a cpu's own queues are all empty,
//     the framework calls steal: take a process from another cpu's queue,
//     preferring high-level processes, and store that cpu in *victim.
//   - There are no IPIs in xv6: an idle cpu sleeps in wfi until its next
//     timer tick (about 100 ms), even if a process is queued for it in
//     the meantime. Think about what that means for a process placed on
//     an idle cpu, and look at the optional idle callback
//     (doc/sched-api.md) and PCPU_POLL.
//
// sched_ncpu() is the number of cpus that run the scheduler (CPUS=n);
// only rqs[0 .. sched_ncpu()-1] are used.
//
// Locking: p->lock -> queue lock, and NEVER more than one queue lock at a
// time (two cpus stealing from each other would deadlock). Counters that
// other cpus read without the lock must be read and written with
// __atomic_load_n / __atomic_store_n. To find a queued process's queue in
// dequeue, p->se.cpu_hint can record the cpu whose queue p was put in.
//
// Tests: mlfqtest with CPUS=1, smptest with CPUS=2 and 3
// (doc/handout.md, task 4).

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sched_param.h"

#define NLEVEL MLFQ_LEVELS

#if NLEVEL < 1 || NLEVEL > SCHED_MAXLEVELS
#error "percpu: MLFQ_LEVELS must be in [1, SCHED_MAXLEVELS]"
#endif

struct runqueue {
  struct spinlock lock;
  // TODO: the queues of one cpu.
} __attribute__((aligned(64))); // one cache line per cpu's queue

static struct runqueue rqs[NCPU];

// Allotment of level k, in ticks.
static int
slice(int level)
{
  return MLFQ_SLICE0 << level;
}

static void
percpu_init(void)
{
  for (int i = 0; i < NCPU; i++)
    initlock(&rqs[i].lock, "percpu_rq");
}

static void
percpu_proc_init(struct proc *p, struct proc *parent)
{
  // TODO
}

static void
percpu_enqueue(struct proc *p, int flags)
{
  // TODO
  panic("sched_percpu: enqueue not implemented");
}

static void
percpu_dequeue(struct proc *p)
{
  // TODO
}

static struct proc *
percpu_pick_next(int cpu)
{
  // TODO
  panic("sched_percpu: pick_next not implemented");
  return 0;
}

static struct proc *
percpu_steal(int thief, int *victim)
{
  // TODO
  return 0;
}

// Optional (see doc/sched-api.md); remove it from the table below if you
// do not use it.
static int
percpu_idle(int cpu)
{
  return 0;
}

static int
percpu_tick(struct proc *cur)
{
  // TODO
  return 1;
}

static int
percpu_should_preempt(struct proc *cur, struct proc *newp)
{
  // TODO
  return 0;
}

static void
percpu_periodic(uint64 now)
{
  // TODO
}

// Report the parameters the policy uses (do not change).
static void
percpu_params(struct sched_params *out)
{
  out->timeslice = slice(0);
  out->nlevels = NLEVEL;
  for (int k = 0; k < NLEVEL; k++)
    out->level_slice[k] = slice(k);
  out->boost_interval = MLFQ_BOOST;
  out->percpu = 1;
  out->steal = PCPU_STEAL;
  out->wake_affine = PCPU_AFFINITY;
  out->idle_poll = PCPU_POLL > 0 ? PCPU_POLL : 0;
}

struct sched_policy sched_percpu = {
  .name = "percpu",
  .init = percpu_init,
  .proc_init = percpu_proc_init,
  .enqueue = percpu_enqueue,
  .dequeue = percpu_dequeue,
  .pick_next = percpu_pick_next,
  .steal = percpu_steal,
  .idle = percpu_idle,
  .tick = percpu_tick,
  .should_preempt = percpu_should_preempt,
  .periodic = percpu_periodic,
  .params = percpu_params,
};
