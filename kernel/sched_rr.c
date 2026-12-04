// Policy "rr": round robin with a fixed time slice.
//
// One global FIFO run queue protected by rq_lock. A process that becomes
// RUNNABLE is appended at the tail with a full time slice, whether it is
// new, just woke up, or used up its slice. Each timer tick charges the
// running process one tick; when its slice reaches 0 it is preempted and
// goes to the tail. A process that sleeps before its slice runs out gets
// a full slice again when it wakes up.
//
// Compared with the original xv6 scheduler (sched_orig.c), which scans
// the process table by slot, the FIFO queue gives strict round-robin
// order: no process can run twice before every other runnable process
// has run once.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sched_param.h"

static struct spinlock rq;
static struct proc *head, *tail;

static void
rr_init(void)
{
  initlock(&rq, "rr_rq");
}

static void
rr_enqueue(struct proc *p, int flags)
{
  // Every enqueue starts a fresh slice: new processes, processes that
  // used up their slice, and processes waking up from sleep.
  p->se.slice_left = TIMESLICE;

  rq_lock(&rq);
  if (p->se.on_rq)
    panic("rr_enqueue: already queued");
  p->se.on_rq = 1;
  p->se.rq_next = 0;
  if (tail)
    tail->se.rq_next = p;
  else
    head = p;
  tail = p;
  rq_unlock(&rq);
}

static struct proc *
rr_pick_next(int cpu)
{
  struct proc *p;

  rq_lock(&rq);
  p = head;
  if (p) {
    head = p->se.rq_next;
    if (head == 0)
      tail = 0;
    p->se.rq_next = 0;
    p->se.on_rq = 0;
  }
  rq_unlock(&rq);
  return p;
}

static int
rr_tick(struct proc *cur)
{
  return --cur->se.slice_left <= 0;
}

static void
rr_params(struct sched_params *out)
{
  out->timeslice = TIMESLICE;
}

struct sched_policy sched_rr = {
  .name = "rr",
  .init = rr_init,
  .enqueue = rr_enqueue,
  .pick_next = rr_pick_next,
  .tick = rr_tick,
  .params = rr_params,
};
