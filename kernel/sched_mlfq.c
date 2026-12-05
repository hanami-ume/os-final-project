// Policy "mlfq": multi-level feedback queue.
//
// MLFQ_LEVELS levels (default 4), level 0 is the highest. Each level has
// a FIFO queue; all queues are protected by one lock. The rules (as in
// OSTEP, "Scheduling: The Multi-Level Feedback Queue"):
//
//   1. A higher level runs before a lower one; a process that becomes
//      RUNNABLE at a higher level than a running one preempts it at that
//      cpu's next tick.
//   2. Processes at the same level take turns (round robin).
//   3. A new process starts at level 0.
//   4. Each level has a time allotment: level_slice[k] = MLFQ_SLICE0 << k
//      ticks (default 1, 2, 4, 8). Once a process has used up its
//      allotment at a level, it moves down one level, no matter how many
//      times it gave up the cpu in between (sleeping does not refill the
//      allotment, so a process cannot stay high by sleeping just before
//      its slice ends). At the lowest level the allotment is refilled and
//      the process goes to the back of the queue.
//   5. Every MLFQ_BOOST ticks, all processes move back to level 0 (so
//      cpu-bound processes cannot starve, and a process that became
//      interactive is treated as such again).
//
// Time is charged per tick (the framework's tick accounting), so a
// process that always sleeps before any timer tick hits it is never
// charged; preventing that would need finer-grained accounting.
//
// Locking: p->lock -> rq. The level and allotment of a queued process are
// changed only with rq held. The boost moves queued processes itself;
// running and sleeping processes notice it (through boost_gen) at their
// next tick or enqueue, both of which hold p->lock.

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

// Boost generation the process last saw.
#define gen priv[0]

static struct spinlock rq;
static struct proc *qhead[NLEVEL], *qtail[NLEVEL];
static uint32 nonempty; // bit k set <=> queue k is non-empty
static uint64 boost_gen;

static int
slice(int level)
{
  return MLFQ_SLICE0 << level;
}

// Highest non-empty level, or NLEVEL if none.
static int
best_level(uint32 bm)
{
  for (int k = 0; k < NLEVEL; k++)
    if (bm & (1u << k))
      return k;
  return NLEVEL;
}

static void
q_append(struct proc *p)
{
  int k = p->se.level;

  p->se.rq_next = 0;
  p->se.rq_prev = qtail[k];
  if (qtail[k])
    qtail[k]->se.rq_next = p;
  else
    qhead[k] = p;
  qtail[k] = p;
  nonempty |= 1u << k;
}

static void
q_remove(struct proc *p)
{
  int k = p->se.level;

  if (p->se.rq_prev)
    p->se.rq_prev->se.rq_next = p->se.rq_next;
  else
    qhead[k] = p->se.rq_next;
  if (p->se.rq_next)
    p->se.rq_next->se.rq_prev = p->se.rq_prev;
  else
    qtail[k] = p->se.rq_prev;
  p->se.rq_next = p->se.rq_prev = 0;
  if (qhead[k] == 0)
    nonempty &= ~(1u << k);
}

// Move p to level 0 with a full allotment if a boost happened since it
// last looked. Caller holds p->lock (and rq if p is queued).
static void
catch_up_boost(struct proc *p, uint64 g)
{
  if (p->se.gen != g) {
    p->se.gen = g;
    p->se.level = 0;
    p->se.slice_left = slice(0);
  }
}

static void
mlfq_init(void)
{
  initlock(&rq, "mlfq_rq");
}

static void
mlfq_proc_init(struct proc *p, struct proc *parent)
{
  p->se.level = 0;
  p->se.slice_left = slice(0);
  p->se.gen = __atomic_load_n(&boost_gen, __ATOMIC_RELAXED);
}

static void
mlfq_enqueue(struct proc *p, int flags)
{
  rq_lock(&rq);
  if (p->se.on_rq)
    panic("mlfq_enqueue: already queued");
  // The allotment is NOT refilled here (rule 4).
  catch_up_boost(p, boost_gen);
  p->se.on_rq = 1;
  q_append(p);
  rq_unlock(&rq);
}

static void
mlfq_dequeue(struct proc *p)
{
  rq_lock(&rq);
  if (p->se.on_rq) {
    q_remove(p);
    p->se.on_rq = 0;
  }
  rq_unlock(&rq);
}

static struct proc *
mlfq_pick_next(int cpu)
{
  struct proc *p = 0;
  int k;

  rq_lock(&rq);
  k = best_level(nonempty);
  if (k < NLEVEL) {
    p = qhead[k];
    q_remove(p);
    p->se.on_rq = 0;
  }
  rq_unlock(&rq);
  return p;
}

static int
mlfq_tick(struct proc *cur)
{
  catch_up_boost(cur, __atomic_load_n(&boost_gen, __ATOMIC_RELAXED));

  int best = best_level(__atomic_load_n(&nonempty, __ATOMIC_RELAXED));
  int resched = best < cur->se.level; // rule 1

  if (--cur->se.slice_left <= 0) {
    if (cur->se.level < NLEVEL - 1) {
      cur->se.level++;
      sched_trace(EV_DEMOTE, cur, cur->se.level);
      resched = 1; // to the back of the lower queue
    } else if (best <= cur->se.level) {
      resched = 1; // round robin at the lowest level
    }
    cur->se.slice_left = slice(cur->se.level);
  }
  return resched;
}

static int
mlfq_should_preempt(struct proc *cur, struct proc *newp)
{
  return newp->se.level < cur->se.level;
}

static void
mlfq_periodic(uint64 now)
{
  if (MLFQ_BOOST <= 0 || now % MLFQ_BOOST != 0)
    return;

  // Trace the boost before anyone can see the new generation, so that a
  // process that catches up with it (and is then demoted) on another cpu
  // is seen doing so after the EV_BOOST event.
  sched_trace(EV_BOOST, 0, (int)(boost_gen + 1));
  rq_lock(&rq);
  uint64 g = ++boost_gen;
  // Processes already at level 0 stay where they are (only their
  // allotment is refilled). Then move the other levels to the back of
  // level 0, highest first, keeping their order. (Re-appending level 0 to
  // itself while walking it would loop forever.)
  for (struct proc *p = qhead[0]; p; p = p->se.rq_next)
    catch_up_boost(p, g);
  for (int k = 1; k < NLEVEL; k++) {
    struct proc *p = qhead[k], *next;
    for (; p; p = next) {
      next = p->se.rq_next;
      q_remove(p);
      catch_up_boost(p, g);
      q_append(p);
    }
  }
  rq_unlock(&rq);
}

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
