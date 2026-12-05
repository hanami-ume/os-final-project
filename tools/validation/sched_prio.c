// Policy "prio": priority scheduling.
//
// TODO (handout task 2). Smaller value = higher priority, in
// [PRIO_MIN, PRIO_MAX]; a new process starts at PRIO_DEFAULT (it does not
// inherit its parent's priority).
//
//   - pick_next takes a process of the highest priority among the
//     RUNNABLE ones. Processes of equal priority take turns, one time
//     slice (TIMESLICE ticks) each, in FIFO order.
//   - At the end of a slice the process gives up the cpu only if another
//     process of the same or higher priority is waiting; otherwise it
//     starts a new slice.
//   - setpriority() (the setprio callback) sets both the current and the
//     base priority; it returns -1 for a priority out of range. Changing
//     the priority of a queued process must keep the queue consistent.
//
// Variants (compile-time, see kernel/sched_param.h; all are graded):
//
//   PREEMPT=1 (default)  preemptive: a process that becomes RUNNABLE with
//                        a higher priority than a running one preempts it
//                        (at that cpu's next tick: implement
//                        should_preempt, and check in tick too).
//   PREEMPT=0            non-preemptive: no preemption by priority; the
//                        running process keeps the cpu until its slice
//                        ends (or it sleeps/exits). Slices still rotate.
//   AGING_INTERVAL=n     dynamic priority: every n ticks, each process that
//                        has waited in a queue for at least n ticks moves up
//                        one priority level (periodic callback). When it
//                        runs, it goes back to its base priority. Trace
//                        each aging step with sched_trace(EV_PRIO, p,
//                        new_prio).
//                        AGING_INTERVAL=0 means static priorities (low
//                        priorities can starve; a test checks that too).
//
// Useful fields (struct sched_entity in kernel/sched.h): prio, base_prio,
// slice_left, on_rq, rq_next/rq_prev, priv[] (anything else, e.g. the tick
// a process was enqueued). The framework already set prio and base_prio
// to PRIO_DEFAULT when the process was created.
//
// Locking: p->lock -> rq (doc/sched-api.md). periodic is called with no
// lock held; it must not take any p->lock while it holds rq.
// Tests: prtest (doc/handout.md, task 2).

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

extern uint ticks;

// One unsorted FIFO list (enqueue order); pick_next scans it for the
// highest priority, so the first of equal priority is the oldest.
#define enq_tick priv[0]

static struct spinlock rq;
static struct proc *head, *tail;

static void
unlink(struct proc *p)
{
  if (p->se.rq_prev)
    p->se.rq_prev->se.rq_next = p->se.rq_next;
  else
    head = p->se.rq_next;
  if (p->se.rq_next)
    p->se.rq_next->se.rq_prev = p->se.rq_prev;
  else
    tail = p->se.rq_prev;
  p->se.rq_next = p->se.rq_prev = 0;
  p->se.on_rq = 0;
}

// Best (smallest) priority among queued processes; rq held.
static int
best_waiting(void)
{
  int best = PRIO_MAX + 1;
  for (struct proc *q = head; q; q = q->se.rq_next)
    if (q->se.prio < best)
      best = q->se.prio;
  return best;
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
  p->se.enq_tick = ticks;
  p->se.rq_next = 0;
  p->se.rq_prev = tail;
  if (tail)
    tail->se.rq_next = p;
  else
    head = p;
  tail = p;
  p->se.on_rq = 1;
  rq_unlock(&rq);
}

// Remove p (RUNNABLE, queued) from the run queue. Called with p->lock
// held, e.g. when p is killed or its priority changes.
static void
prio_dequeue(struct proc *p)
{
  rq_lock(&rq);
  if (p->se.on_rq)
    unlink(p);
  rq_unlock(&rq);
}

static struct proc *
prio_pick_next(int cpu)
{
  struct proc *best = 0;
  rq_lock(&rq);
  for (struct proc *q = head; q; q = q->se.rq_next)
    if (best == 0 || q->se.prio < best->se.prio)
      best = q;
  if (best) {
    unlink(best);
    best->se.prio = best->se.base_prio; // aging is undone when it runs
  }
  rq_unlock(&rq);
  return best;
}

static int
prio_tick(struct proc *cur)
{
  int best, end = --cur->se.slice_left <= 0;

  rq_lock(&rq);
  best = best_waiting();
  rq_unlock(&rq);
  if (PREEMPT && best < cur->se.prio)
    return 1;
  if (end) {
    if (best <= cur->se.prio)
      return 1;
    cur->se.slice_left = TIMESLICE; // nobody as important waits: go on
  }
  return 0;
}

// newp just became RUNNABLE; return 1 if it should preempt cur.
static int
prio_should_preempt(struct proc *cur, struct proc *newp)
{
  return PREEMPT && newp->se.prio < cur->se.prio;
}

// Called on cpu 0 once per tick, with no locks held: aging.
static void
prio_periodic(uint64 now)
{
  if (AGING_INTERVAL <= 0)
    return;
  rq_lock(&rq);
  for (struct proc *q = head; q; q = q->se.rq_next) {
    if (now - q->se.enq_tick >= AGING_INTERVAL) {
      q->se.enq_tick = now;
      if (q->se.prio > PRIO_MIN) {
        q->se.prio--;
        sched_trace(EV_PRIO, q, q->se.prio);
      }
    }
  }
  rq_unlock(&rq);
}

static int
prio_setprio(struct proc *p, int prio)
{
  if (prio < PRIO_MIN || prio > PRIO_MAX)
    return -1;
  rq_lock(&rq); // p may be queued: the list is scanned under rq
  p->se.prio = p->se.base_prio = prio;
  rq_unlock(&rq);
  return 0;
}

// Report the parameters the policy uses (do not change).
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
