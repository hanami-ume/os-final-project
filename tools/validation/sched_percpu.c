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
//      not refill it.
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

#define gen priv[0] // boost generation p last saw

// One list per cpu in enqueue order; the first process of the highest
// level runs next. slice_left is what is left of the allotment at the
// current level, kept across sleeps.
struct runqueue {
  struct spinlock lock;
  struct proc *head, *tail;
  int nr;                       // queued processes; read without the lock
} __attribute__((aligned(64))); // one cache line per cpu's queue

static struct runqueue rqs[NCPU];
static uint64 boost_gen;

static int
ncpus(void)
{
  int n = sched_ncpu();
  return n < 1 ? 1 : n > NCPU ? NCPU : n;
}

static int
nr(int i)
{
  return __atomic_load_n(&rqs[i].nr, __ATOMIC_RELAXED);
}

static void
q_append(struct runqueue *rq, struct proc *p)
{
  p->se.rq_next = 0;
  p->se.rq_prev = rq->tail;
  if (rq->tail)
    rq->tail->se.rq_next = p;
  else
    rq->head = p;
  rq->tail = p;
  p->se.on_rq = 1;
  __atomic_store_n(&rq->nr, rq->nr + 1, __ATOMIC_RELAXED);
}

static void
q_unlink(struct runqueue *rq, struct proc *p)
{
  if (p->se.rq_prev)
    p->se.rq_prev->se.rq_next = p->se.rq_next;
  else
    rq->head = p->se.rq_next;
  if (p->se.rq_next)
    p->se.rq_next->se.rq_prev = p->se.rq_prev;
  else
    rq->tail = p->se.rq_prev;
  p->se.rq_next = p->se.rq_prev = 0;
  p->se.on_rq = 0;
  __atomic_store_n(&rq->nr, rq->nr - 1, __ATOMIC_RELAXED);
}

// First process of the highest level; rq held.
static struct proc *
q_best(struct runqueue *rq)
{
  struct proc *best = 0;
  for (struct proc *q = rq->head; q; q = q->se.rq_next)
    if (best == 0 || q->se.level < best->se.level)
      best = q;
  return best;
}

static void
reset_top(struct proc *p, uint64 g)
{
  p->se.level = 0;
  p->se.slice_left = MLFQ_SLICE0;
  p->se.gen = g;
}

static void
catch_up(struct proc *p)
{
  uint64 g = __atomic_load_n(&boost_gen, __ATOMIC_ACQUIRE);
  if (p->se.gen != g)
    reset_top(p, g);
}

// Queued processes plus the running one.
static int
load(int i)
{
  extern struct cpu cpus[NCPU];
  return nr(i) + (__atomic_load_n(&cpus[i].proc, __ATOMIC_RELAXED) != 0);
}

static int
least_loaded(void)
{
  int me = cpuid(), best = me, bl = load(me);
  for (int i = 0; i < ncpus(); i++) {
    int l = load(i);
    if (l < bl) {
      best = i;
      bl = l;
    }
  }
  return best;
}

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
  reset_top(p, __atomic_load_n(&boost_gen, __ATOMIC_ACQUIRE));
}

static void
percpu_enqueue(struct proc *p, int flags)
{
  int cpu;
  if (flags == ENQ_NEW)
    cpu = least_loaded();
  else if (flags == ENQ_WAKEUP)
    cpu = PCPU_AFFINITY && p->acct.last_cpu >= 0 ? p->acct.last_cpu
                                                 : least_loaded();
  else
    cpu = cpuid();
  struct runqueue *rq = &rqs[cpu];
  rq_lock(&rq->lock);
  catch_up(p);
  p->se.cpu_hint = cpu;
  q_append(rq, p);
  rq_unlock(&rq->lock);
}

static void
percpu_dequeue(struct proc *p)
{
  struct runqueue *rq = &rqs[p->se.cpu_hint];
  rq_lock(&rq->lock);
  if (p->se.on_rq)
    q_unlink(rq, p);
  rq_unlock(&rq->lock);
}

static struct proc *
percpu_pick_next(int cpu)
{
  struct runqueue *rq = &rqs[cpu];
  if (nr(cpu) == 0)
    return 0;
  rq_lock(&rq->lock);
  struct proc *p = q_best(rq);
  if (p)
    q_unlink(rq, p);
  rq_unlock(&rq->lock);
  return p;
}

static struct proc *
percpu_steal(int thief, int *victim)
{
  if (!PCPU_STEAL)
    return 0;
  // The cpu with the most queued processes; only its lock is taken.
  int v = -1, most = 0;
  for (int i = 0; i < ncpus(); i++) {
    if (i != thief && nr(i) > most) {
      v = i;
      most = nr(i);
    }
  }
  if (v < 0)
    return 0;
  struct runqueue *rq = &rqs[v];
  rq_lock(&rq->lock);
  struct proc *p = q_best(rq);
  if (p)
    q_unlink(rq, p);
  rq_unlock(&rq->lock);
  if (p)
    *victim = v;
  return p;
}

// Optional (see doc/sched-api.md); remove it from the table below if you
// do not use it.
static int
percpu_idle(int cpu)
{
  // No IPIs: watch the queues a little before sleeping until the next tick.
  if (PCPU_POLL <= 0)
    return 0;
  uint64 end = r_time() + PCPU_POLL;
  int found = 0;
  intr_on();
  while (!found && r_time() < end)
    for (int i = 0; i < ncpus() && !found; i++)
      if ((i == cpu || PCPU_STEAL) && nr(i) > 0)
        found = 1;
  intr_off();
  return found;
}

static int
percpu_tick(struct proc *cur)
{
  catch_up(cur);
  struct runqueue *rq = &rqs[cpuid()];
  int best = NLEVEL;
  if (nr(cpuid()) > 0) {
    rq_lock(&rq->lock);
    struct proc *b = q_best(rq);
    if (b)
      best = b->se.level;
    rq_unlock(&rq->lock);
  }
  if (--cur->se.slice_left <= 0) {
    cur->se.slice_left = slice(cur->se.level);
    if (cur->se.level < NLEVEL - 1) {
      cur->se.level++;
      cur->se.slice_left = slice(cur->se.level);
      sched_trace(EV_DEMOTE, cur, cur->se.level);
      return 1;
    }
    return best <= cur->se.level; // bottom: round robin if anybody waits
  }
  return best < cur->se.level;
}

static int
percpu_should_preempt(struct proc *cur, struct proc *newp)
{
  return newp->se.cpu_hint == cur->acct.last_cpu &&
         newp->se.level < cur->se.level;
}

static void
percpu_periodic(uint64 now)
{
  if (MLFQ_BOOST <= 0 || now % MLFQ_BOOST != 0)
    return;
  sched_trace(EV_BOOST, 0, 0); // before anybody can see the boost
  uint64 g = boost_gen + 1;
  __atomic_store_n(&boost_gen, g, __ATOMIC_RELEASE);
  for (int i = 0; i < ncpus(); i++) {
    struct runqueue *rq = &rqs[i];
    rq_lock(&rq->lock);
    for (struct proc *q = rq->head; q; q = q->se.rq_next)
      reset_top(q, g);
    rq_unlock(&rq->lock);
  }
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
