// Policy "prio": priority scheduling.
//
// Smaller value = higher priority, in [PRIO_MIN, PRIO_MAX]. There is one
// FIFO queue per priority and a bitmap of the non-empty queues, all
// protected by one lock. pick_next takes the head of the highest-priority
// non-empty queue; processes of equal priority take turns, one time slice
// (TIMESLICE ticks) each.
//
// Variants (compile-time, see kernel/sched_param.h):
//
//   PREEMPT=1 (default)  preemptive: a process that becomes RUNNABLE with
//                        a higher priority than a running one preempts it
//                        at that cpu's next tick.
//   PREEMPT=0            non-preemptive: no preemption by priority; the
//                        running process keeps the cpu until its slice
//                        ends (or it sleeps/exits). Slices still rotate.
//   AGING_INTERVAL=n     dynamic priority: every n ticks, each process that
//                        has waited in a queue for at least n ticks moves up
//                        one priority level. When it runs, it goes back to
//                        its base priority. AGING_INTERVAL=0 means static
//                        priorities (low-priority processes can starve).
//
// At the end of a slice the process gives up the cpu only if another
// process of the same or higher priority is waiting; otherwise it starts
// a new slice. New processes start at PRIO_DEFAULT (they do not inherit
// the parent's priority); setpriority() sets both the current and the
// base priority.
//
// Locking: p->lock -> rq. The priority of a queued process is changed only
// with rq held (aging holds only rq; setprio holds p->lock and rq).

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sched_param.h"

#define NPRIO (PRIO_MAX - PRIO_MIN + 1)

#if NPRIO > 32 || NPRIO < 1
#error "prio: PRIO_MAX - PRIO_MIN + 1 must be in [1, 32]"
#endif
#if PRIO_DEFAULT < PRIO_MIN || PRIO_DEFAULT > PRIO_MAX
#error "prio: PRIO_DEFAULT out of range"
#endif

// Tick at which a queued process was enqueued or last aged.
#define enq_tick priv[0]

static struct spinlock rq;
static struct proc *qhead[NPRIO], *qtail[NPRIO];
static uint32 bitmap; // bit i set <=> queue i is non-empty

// Index of the highest-priority non-empty queue, or NPRIO if none.
static int
best_queue(uint32 bm)
{
  // The kernel has no libgcc (__builtin_ctz) and rv64gc has no ctz
  // instruction; NPRIO is small.
  for (int q = 0; q < NPRIO; q++)
    if (bm & (1u << q))
      return q;
  return NPRIO;
}

// Append p to queue q. Caller holds rq.
static void
q_append(struct proc *p, int q)
{
  p->se.rq_next = 0;
  p->se.rq_prev = qtail[q];
  if (qtail[q])
    qtail[q]->se.rq_next = p;
  else
    qhead[q] = p;
  qtail[q] = p;
  bitmap |= 1u << q;
}

// Remove p from queue q. Caller holds rq.
static void
q_remove(struct proc *p, int q)
{
  if (p->se.rq_prev)
    p->se.rq_prev->se.rq_next = p->se.rq_next;
  else
    qhead[q] = p->se.rq_next;
  if (p->se.rq_next)
    p->se.rq_next->se.rq_prev = p->se.rq_prev;
  else
    qtail[q] = p->se.rq_prev;
  p->se.rq_next = p->se.rq_prev = 0;
  if (qhead[q] == 0)
    bitmap &= ~(1u << q);
}

static void
prio_init(void)
{
  initlock(&rq, "prio_rq");
}

static void
prio_enqueue(struct proc *p, int flags)
{
  p->se.slice_left = TIMESLICE;

  rq_lock(&rq);
  if (p->se.on_rq)
    panic("prio_enqueue: already queued");
  p->se.on_rq = 1;
  p->se.enq_tick = ticks;
  q_append(p, p->se.prio - PRIO_MIN);
  rq_unlock(&rq);
}

static void
prio_dequeue(struct proc *p)
{
  rq_lock(&rq);
  if (p->se.on_rq) {
    q_remove(p, p->se.prio - PRIO_MIN);
    p->se.on_rq = 0;
  }
  rq_unlock(&rq);
}

static struct proc *
prio_pick_next(int cpu)
{
  struct proc *p = 0;
  int q;

  rq_lock(&rq);
  q = best_queue(bitmap);
  if (q < NPRIO) {
    p = qhead[q];
    q_remove(p, q);
    p->se.on_rq = 0;
    // Aging only helps a process get the cpu; once it runs it goes back
    // to its base priority.
    p->se.prio = p->se.base_prio;
  }
  rq_unlock(&rq);
  return p;
}

static int
prio_tick(struct proc *cur)
{
  // Read without rq: a slightly stale bitmap only delays a decision by
  // one tick.
  int best = best_queue(__atomic_load_n(&bitmap, __ATOMIC_RELAXED));
  int mine = cur->se.prio - PRIO_MIN;

  // Preemptive: a waiting process has a higher priority (it may have been
  // aged past us, which should_preempt does not see).
  if (PREEMPT && best < mine)
    return 1;
  if (--cur->se.slice_left > 0)
    return 0;
  // End of slice: give way to processes of the same or higher priority.
  if (best <= mine)
    return 1;
  cur->se.slice_left = TIMESLICE;
  return 0;
}

static int
prio_should_preempt(struct proc *cur, struct proc *newp)
{
  return PREEMPT && newp->se.prio < cur->se.prio;
}

static void
prio_periodic(uint64 now)
{
  if (AGING_INTERVAL <= 0 || now % AGING_INTERVAL != 0)
    return;

  rq_lock(&rq);
  // Queue 0 cannot go higher. Going from high to low priority, a process
  // moved from q to q-1 is not visited again in this pass.
  for (int q = 1; q < NPRIO; q++) {
    struct proc *p = qhead[q], *next;
    for (; p; p = next) {
      next = p->se.rq_next;
      if (now - p->se.enq_tick < AGING_INTERVAL)
        continue;
      q_remove(p, q);
      p->se.prio--;
      p->se.enq_tick = now;
      q_append(p, q - 1);
      sched_trace(EV_PRIO, p, p->se.prio);
    }
  }
  rq_unlock(&rq);
}

static int
prio_setprio(struct proc *p, int prio)
{
  if (prio < PRIO_MIN || prio > PRIO_MAX)
    return -1;
  rq_lock(&rq);
  if (p->se.on_rq) {
    q_remove(p, p->se.prio - PRIO_MIN);
    p->se.prio = p->se.base_prio = prio;
    p->se.enq_tick = ticks;
    q_append(p, prio - PRIO_MIN);
  } else {
    p->se.prio = p->se.base_prio = prio;
  }
  rq_unlock(&rq);
  return 0;
}

static void
prio_params(struct sched_params *out)
{
  out->timeslice = TIMESLICE;
  out->prio_min = PRIO_MIN;
  out->prio_max = PRIO_MAX;
  out->prio_default = PRIO_DEFAULT;
  out->aging_interval = AGING_INTERVAL;
  out->preemptive = PREEMPT;
}

struct sched_policy sched_prio = {
  .name = "prio",
  .init = prio_init,
  .enqueue = prio_enqueue,
  .dequeue = prio_dequeue,
  .pick_next = prio_pick_next,
  .tick = prio_tick,
  .should_preempt = prio_should_preempt,
  .periodic = prio_periodic,
  .setprio = prio_setprio,
  .params = prio_params,
};
