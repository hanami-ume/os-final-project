// Policy "mlfq": multi-level feedback queue.
//
// TODO (handout task 3). MLFQ_LEVELS levels (default 4), level 0 is the
// highest; one global run queue structure protected by one lock. The
// rules (as in OSTEP, "Scheduling: The Multi-Level Feedback Queue"):
//
//   1. A higher level runs before a lower one; a process that becomes
//      RUNNABLE at a higher level than a running one preempts it at that
//      cpu's next tick.
//   2. Processes at the same level take turns (round robin).
//   3. A new process starts at level 0.
//   4. Each level has a time allotment: level k gets MLFQ_SLICE0 << k
//      ticks (default 1, 2, 4, 8; use slice(k)). Once a process has used
//      up its allotment at a level, it moves down one level, no matter
//      how many times it gave up the cpu in between: sleeping must NOT
//      refill the allotment, or a process could stay at the top by
//      sleeping just before its slice ends (mlfq_gaming tests this). At
//      the lowest level the allotment is refilled; the process goes to the
//      back of the queue if another process of that level or higher is
//      waiting, otherwise it just goes on (no needless context switch).
//   5. Every MLFQ_BOOST ticks (0 = never), all processes move back to
//      level 0: queued ones, and also running and sleeping ones.
//
// Every demotion must be traced with sched_trace(EV_DEMOTE, p, new_level)
// and every boost with sched_trace(EV_BOOST, 0, 0): the tests check the
// rules on the trace. p->se.level is reported by getpinfo. With several
// cpus, trace EV_BOOST before any process can see the boost; otherwise a
// demotion after the boost may appear before EV_BOOST in the trace.
//
// Hint for rule 5: boosting a running or sleeping process needs its
// p->lock, which periodic must not take while holding the queue lock.
// One way: keep a global boost counter; each process remembers the last
// value it saw (in p->se.priv[]) and catches up at its next tick or
// enqueue, which hold p->lock.
//
// Tests: mlfqtest (doc/handout.md, task 3).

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
#error "mlfq: MLFQ_LEVELS must be in [1, SCHED_MAXLEVELS]"
#endif

static struct spinlock rq;
// TODO: the queues.

// Allotment of level k, in ticks.
static int
slice(int level)
{
  return MLFQ_SLICE0 << level;
}

static void
mlfq_init(void)
{
  initlock(&rq, "mlfq_rq");
}

// Initialize the policy fields of a new process (p->lock held).
static void
mlfq_proc_init(struct proc *p, struct proc *parent)
{
  // TODO
}

static void
mlfq_enqueue(struct proc *p, int flags)
{
  // TODO
  panic("sched_mlfq: enqueue not implemented");
}

static void
mlfq_dequeue(struct proc *p)
{
  // TODO
}

static struct proc *
mlfq_pick_next(int cpu)
{
  // TODO
  panic("sched_mlfq: pick_next not implemented");
  return 0;
}

static int
mlfq_tick(struct proc *cur)
{
  // TODO
  return 1;
}

static int
mlfq_should_preempt(struct proc *cur, struct proc *newp)
{
  // TODO
  return 0;
}

// Called on cpu 0 once per tick, with no locks held: the boost.
static void
mlfq_periodic(uint64 now)
{
  // TODO
}

// Report the parameters the policy uses (do not change).
static void
mlfq_params(struct sched_params *out)
{
  out->timeslice = slice(0);
  out->nlevels = NLEVEL;
  for (int k = 0; k < NLEVEL; k++)
    out->level_slice[k] = slice(k);
  out->boost_interval = MLFQ_BOOST;
}

struct sched_policy sched_mlfq = {
  .name = "mlfq",
  .init = mlfq_init,
  .proc_init = mlfq_proc_init,
  .enqueue = mlfq_enqueue,
  .dequeue = mlfq_dequeue,
  .pick_next = mlfq_pick_next,
  .tick = mlfq_tick,
  .should_preempt = mlfq_should_preempt,
  .periodic = mlfq_periodic,
  .params = mlfq_params,
};
