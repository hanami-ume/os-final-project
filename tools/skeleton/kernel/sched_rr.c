// Policy "rr": round robin with a fixed time slice.
//
// TODO (handout task 1). One global FIFO run queue protected by one
// spinlock:
//
//   - A process that becomes RUNNABLE (new, woken up, preempted at the end
//     of its slice, or yielding) is appended at the tail with a full time
//     slice of TIMESLICE ticks.
//   - pick_next removes and returns the head of the queue.
//   - Each timer tick charges the running process one tick; when its slice
//     reaches 0 it must give up the cpu (tick returns 1), and goes to the
//     tail (the framework calls enqueue with ENQ_PREEMPT).
//   - A process that sleeps before its slice runs out gets a full slice
//     again when it wakes up.
//
// Read doc/sched-api.md first: which callbacks are called with which
// locks held, and the lock order p->lock -> run-queue lock. Use rq_lock()
// and rq_unlock() for the run-queue lock (they count lock contention for
// getschedstat). struct sched_entity (kernel/sched.h) has the fields you
// need: slice_left, on_rq, rq_next.
//
// kernel/sched_orig.c is a complete (queue-less) policy you can compare
// with. Tests: rrtest (doc/handout.md, task 1).

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sched_param.h"

static struct spinlock rq;
// TODO: the queue itself (head and tail pointers?).

static void
rr_init(void)
{
  initlock(&rq, "rr_rq");
}

// p just became RUNNABLE (flags: ENQ_NEW, ENQ_WAKEUP, ENQ_PREEMPT or
// ENQ_YIELD). Called with p->lock held.
static void
rr_enqueue(struct proc *p, int flags)
{
  // TODO: give p a full slice and append it to the queue.
  panic("sched_rr: enqueue not implemented");
}

// Remove and return the next process to run on cpu, or 0 if there is
// none. Called with no p->lock held.
static struct proc *
rr_pick_next(int cpu)
{
  // TODO
  panic("sched_rr: pick_next not implemented");
  return 0;
}

// Timer tick while cur runs. Called with cur->lock held. Return 1 to make
// cur give up the cpu.
static int
rr_tick(struct proc *cur)
{
  // TODO
  return 1;
}

// Report the parameters the policy uses (tests read them with
// getschedparams; do not change).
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
