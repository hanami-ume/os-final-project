// Policy "percpu": per-cpu multi-level feedback queues with work stealing
// and wakeup affinity (OS Lab 10, task 2, option A).
//
// Each cpu has its own MLFQ: MLFQ_LEVELS levels (default 4) with one FIFO
// queue each, a bitmap of the non-empty levels, a count of queued
// processes, and its own lock. Inside one cpu the rules are those of the
// "mlfq" policy (kernel/sched_mlfq.c):
//
//   1. A higher level runs before a lower one; a process that becomes
//      RUNNABLE in this cpu's queue at a higher level than the process
//      running on this cpu preempts it at the next tick.
//   2. Processes at the same level take turns (round robin).
//   3. A new process starts at level 0.
//   4. Level k has an allotment of MLFQ_SLICE0 << k ticks (default 1, 2,
//      4, 8: short at the top, long at the bottom). A process that uses up
//      its allotment moves down one level; sleeping does not refill it.
//   5. Every MLFQ_BOOST ticks, every process on every cpu moves back to
//      level 0.
//
// Across cpus:
//
//   - Placement. A new process goes to the least-loaded cpu (queued
//     processes + the running one; ties go to the current cpu, then to the
//     lowest id). A woken process goes back to the cpu it last ran on
//     (cache affinity, PCPU_AFFINITY=1), or to the least-loaded cpu
//     (PCPU_AFFINITY=0). A preempted or yielding process stays on the
//     current cpu.
//   - Work stealing (PCPU_STEAL=1). When a cpu's own queues are all empty,
//     it looks for a victim: any cpu with queued processes. It prefers the
//     one whose best queued level is highest, then the one with the most
//     queued processes, and takes the process at the tail of the victim's
//     highest non-empty level (a high-priority process that has waited the
//     least there, so it is least likely to be next on the victim).
//     A lone process queued on an idle cpu is stolen too: there are no
//     IPIs, so that cpu sleeps in wfi until its next timer tick (up to a
//     whole tick away), while the thief can run the process now. Without
//     this, every fork or wakeup that lands on an idle cpu costs up to a
//     tick (usertests' twochildren took over 10 minutes instead of
//     seconds).
//   - Idle polling (PCPU_POLL). An idle cpu watches the queues for a while
//     before it sleeps in wfi, so a cpu that went idle a moment ago picks
//     up new work at once; see percpu_idle().
//
// Locking: p->lock -> rq[i]; never more than one rq lock at a time
// (stealing reads other cpus' counters without locks, then takes only the
// victim's lock and re-checks). nonempty[i] and nr[i] change only with
// rq[i] held and may be read without it (a stale value only delays a
// decision). p->se.cpu_hint is the cpu whose queue p was last put in; it
// changes only in enqueue, with p->lock held, so dequeue can find the
// queue. The level and allotment of a queued process change only with its
// queue's lock held. The boost locks each cpu's queue in turn; running and
// sleeping processes notice it through boost_gen, as in "mlfq".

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

// Boost generation the process last saw.
#define gen priv[0]

struct runqueue {
  struct spinlock lock;
  struct proc *head[NLEVEL], *tail[NLEVEL];
  uint32 nonempty; // bit k set <=> level k is non-empty
  int nr;          // queued processes
} __attribute__((aligned(64)));

static struct runqueue rqs[NCPU];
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

static uint32
load_nonempty(struct runqueue *rq)
{
  return __atomic_load_n(&rq->nonempty, __ATOMIC_RELAXED);
}

static int
load_nr(struct runqueue *rq)
{
  return __atomic_load_n(&rq->nr, __ATOMIC_RELAXED);
}

// Append p to its level in rq. Caller holds rq->lock.
static void
q_append(struct runqueue *rq, struct proc *p)
{
  int k = p->se.level;

  p->se.rq_next = 0;
  p->se.rq_prev = rq->tail[k];
  if (rq->tail[k])
    rq->tail[k]->se.rq_next = p;
  else
    rq->head[k] = p;
  rq->tail[k] = p;
  __atomic_store_n(&rq->nonempty, rq->nonempty | (1u << k), __ATOMIC_RELAXED);
  __atomic_store_n(&rq->nr, rq->nr + 1, __ATOMIC_RELAXED);
}

// Remove p from its level in rq. Caller holds rq->lock.
static void
q_remove(struct runqueue *rq, struct proc *p)
{
  int k = p->se.level;

  if (p->se.rq_prev)
    p->se.rq_prev->se.rq_next = p->se.rq_next;
  else
    rq->head[k] = p->se.rq_next;
  if (p->se.rq_next)
    p->se.rq_next->se.rq_prev = p->se.rq_prev;
  else
    rq->tail[k] = p->se.rq_prev;
  p->se.rq_next = p->se.rq_prev = 0;
  if (rq->head[k] == 0)
    __atomic_store_n(&rq->nonempty, rq->nonempty & ~(1u << k),
                     __ATOMIC_RELAXED);
  __atomic_store_n(&rq->nr, rq->nr - 1, __ATOMIC_RELAXED);
}

// Move p to level 0 with a full allotment if a boost happened since it
// last looked. Caller holds p->lock, or the lock of the queue p is in.
static void
catch_up_boost(struct proc *p, uint64 g)
{
  if (p->se.gen != g) {
    p->se.gen = g;
    p->se.level = 0;
    p->se.slice_left = slice(0);
  }
}

static int
ncpu(void)
{
  int n = sched_ncpu();
  return n < 1 ? 1 : n > NCPU ? NCPU : n;
}

// Queued processes plus the running one.
static int
load(int i)
{
  return load_nr(&rqs[i]) +
         (__atomic_load_n(&cpus[i].proc, __ATOMIC_RELAXED) != 0);
}

// The least-loaded cpu; ties go to the current cpu, then the lowest id.
static int
least_loaded(void)
{
  int me = cpuid(), best = me, bestload = load(me);

  for (int i = 0; i < ncpu(); i++) {
    int l = load(i);
    if (l < bestload) {
      best = i;
      bestload = l;
    }
  }
  return best;
}

static void
percpu_init(void)
{
  for (int i = 0; i < NCPU; i++)
    initlock(&rqs[i].lock, "pcpu_rq");
}

static void
percpu_proc_init(struct proc *p, struct proc *parent)
{
  p->se.level = 0;
  p->se.slice_left = slice(0);
  p->se.gen = __atomic_load_n(&boost_gen, __ATOMIC_RELAXED);
}

static void
percpu_enqueue(struct proc *p, int flags)
{
  int cpu;

  if (p->pincpu)
    cpu = p->pincpu - cpus;
  else if (flags == ENQ_NEW)
    cpu = least_loaded();
  else if (flags == ENQ_WAKEUP)
    cpu = PCPU_AFFINITY && p->acct.last_cpu >= 0 ? p->acct.last_cpu
                                                 : least_loaded();
  else
    cpu = cpuid(); // preempted or yielding: stay here

  struct runqueue *rq = &rqs[cpu];
  rq_lock(&rq->lock);
  if (p->se.on_rq)
    panic("percpu_enqueue: already queued");
  // The allotment is NOT refilled here (rule 4).
  catch_up_boost(p, boost_gen);
  p->se.cpu_hint = cpu;
  p->se.on_rq = 1;
  q_append(rq, p);
  rq_unlock(&rq->lock);
}

static void
percpu_dequeue(struct proc *p)
{
  struct runqueue *rq = &rqs[p->se.cpu_hint];

  rq_lock(&rq->lock);
  if (p->se.on_rq) {
    q_remove(rq, p);
    p->se.on_rq = 0;
  }
  rq_unlock(&rq->lock);
}

static struct proc *
percpu_pick_next(int cpu)
{
  struct runqueue *rq = &rqs[cpu];
  struct proc *p = 0;

  // Do not take the lock just to find out the queue is empty: idle cpus
  // call this in a loop.
  if (load_nr(rq) == 0)
    return 0;

  rq_lock(&rq->lock);
  int k = best_level(rq->nonempty);
  if (k < NLEVEL) {
    p = rq->head[k];
    q_remove(rq, p);
    p->se.on_rq = 0;
  }
  rq_unlock(&rq->lock);
  return p;
}

static struct proc *
percpu_steal(int thief, int *victim)
{
  int v = -1, vlevel = NLEVEL, vnr = 0;
  struct proc *p = 0;

  if (!PCPU_STEAL)
    return 0;

  // Choose a victim without taking any lock.
  for (int i = 0; i < ncpu(); i++) {
    if (i == thief)
      continue;
    struct runqueue *rq = &rqs[i];
    int n = load_nr(rq);
    if (n == 0)
      continue;
    int k = best_level(load_nonempty(rq));
    if (k < vlevel || (k == vlevel && n > vnr)) {
      v = i;
      vlevel = k;
      vnr = n;
    }
  }
  if (v < 0)
    return 0;

  // Hold only the victim's lock, and check again.
  struct runqueue *rq = &rqs[v];
  rq_lock(&rq->lock);
  // Take the tail of the highest non-empty level, skipping processes
  // pinned with cpupin() (they must stay on their cpu); if a whole level
  // is pinned, try the next one. pincpu is only written by the process
  // itself before it is queued, so reading it under the queue lock is safe.
  for (int k = best_level(rq->nonempty); k < NLEVEL && !p; k++) {
    if (!(rq->nonempty & (1u << k)))
      continue;
    struct proc *cand = rq->tail[k];
    while (cand && cand->pincpu)
      cand = cand->se.rq_prev;
    if (cand) {
      p = cand;
      q_remove(rq, p);
      p->se.on_rq = 0;
      *victim = v;
    }
  }
  rq_unlock(&rq->lock);
  return p;
}

// Idle polling. Before an idle cpu sleeps in wfi, it watches the queues
// for up to PCPU_POLL timer cycles: its own, and the others' if stealing
// is on. Without IPIs, work that shows up after a cpu went to sleep
// waits for that cpu's next tick unless a busy cpu runs out of work and
// steals it. A polling cpu picks it up at once. (usertests' reparent2:
// init, reaping orphans, waited about 1 ms each time it was woken, until a
// busy cpu finished its current process and stole it, while a third cpu
// slept. It fell behind and the process table filled up.) Reads are
// lock-free; interrupts are on while polling.
static int
percpu_idle(int cpu)
{
  if (PCPU_POLL <= 0)
    return 0;
  uint64 end = r_time() + PCPU_POLL;
  int found = 0;
  intr_on();
  while (!found && r_time() < end) {
    for (int i = 0; i < ncpu() && !found; i++)
      if ((i == cpu || PCPU_STEAL) && load_nr(&rqs[i]) > 0)
        found = 1;
  }
  intr_off();
  return found;
}

static int
percpu_tick(struct proc *cur)
{
  catch_up_boost(cur, __atomic_load_n(&boost_gen, __ATOMIC_RELAXED));

  int best = best_level(load_nonempty(&rqs[cpuid()]));
  int resched = best < cur->se.level; // rule 1, this cpu only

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

// newp only competes with the process running on the cpu whose queue it
// was put in.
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

  // Trace the boost before anyone can see the new generation, so that a
  // process that catches up with it (and is then demoted) on another cpu
  // is seen doing so after the EV_BOOST event.
  sched_trace(EV_BOOST, 0, (int)(boost_gen + 1));
  uint64 g = __atomic_add_fetch(&boost_gen, 1, __ATOMIC_RELAXED);
  for (int i = 0; i < NCPU; i++) {
    struct runqueue *rq = &rqs[i];
    rq_lock(&rq->lock);
    // As in "mlfq": level 0 stays in place (re-appending it to itself
    // while walking it would loop forever); the other levels move to the
    // back of level 0, highest first, keeping their order.
    for (struct proc *p = rq->head[0]; p; p = p->se.rq_next)
      catch_up_boost(p, g);
    for (int k = 1; k < NLEVEL; k++) {
      struct proc *p = rq->head[k], *next;
      for (; p; p = next) {
        next = p->se.rq_next;
        q_remove(rq, p);
        catch_up_boost(p, g);
        q_append(rq, p);
      }
    }
    rq_unlock(&rq->lock);
  }
}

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
