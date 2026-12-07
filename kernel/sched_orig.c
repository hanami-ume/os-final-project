// Policy "orig": the original xv6 scheduler, as a framework policy.
//
// No run queue: each cpu scans the process table circularly, starting
// after the slot it picked last, and runs the first RUNNABLE process.
// Every timer tick preempts the running process (time slice = 1 tick).
// This is the baseline the other policies are compared against.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

extern struct proc proc[NPROC];

static int cursor[NCPU]; // next slot to scan, per cpu

static void
orig_enqueue(struct proc *p, int flags)
{
  // Nothing to do: RUNNABLE processes are found by scanning proc[].
}

static struct proc *
orig_pick_next(int cpu)
{
  int start = cursor[cpu];

  for (int k = 0; k < NPROC; k++) {
    int i = (start + k) % NPROC;
    struct proc *p = &proc[i];
    int runnable;

    acquire(&p->lock);
    runnable = (p->state == RUNNABLE &&
                (!p->pincpu || p->pincpu == &cpus[cpu]));
    release(&p->lock);
    if (runnable) {
      cursor[cpu] = (i + 1) % NPROC;
      // Another cpu may take p before the framework locks it again;
      // the framework re-checks p->state.
      return p;
    }
  }
  return 0;
}

static int
orig_tick(struct proc *cur)
{
  return 1; // yield on every tick
}

static void
orig_params(struct sched_params *out)
{
  out->timeslice = 1;
  out->preemptive = 0;
}

struct sched_policy sched_orig = {
  .name = "orig",
  .enqueue = orig_enqueue,
  .pick_next = orig_pick_next,
  .tick = orig_tick,
  .params = orig_params,
};
