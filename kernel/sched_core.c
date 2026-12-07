// Scheduler framework: mechanism shared by all policies.
// See sched.h and doc/sched-api.md.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sched_param.h"

#ifndef SCHED_POLICY
#error "SCHED_POLICY not defined (build with make SCHED=<name>)"
#endif

extern struct sched_policy SCHED_POLICY;
struct sched_policy *cur_policy = &SCHED_POLICY;

extern struct proc proc[NPROC];
extern uint ticks;

static int ncpu_online;

//
// Tracing.
//
// A fixed-size FIFO of events. When the buffer is full new events are
// dropped and counted, so that a test can tell the trace is incomplete.
//
#define TRACE_SIZE 8192

static struct {
  struct spinlock lock;
  int on;
  uint head; // next event to read
  uint tail; // next free slot
  uint64 dropped;
  struct sched_event ev[TRACE_SIZE];
} trace;

void
sched_trace(int type, struct proc *p, int arg)
{
  if (!__atomic_load_n(&trace.on, __ATOMIC_RELAXED))
    return;

  push_off();
  int cpu = cpuid();
  acquire(&trace.lock);
  if (trace.on) {
    if (trace.tail - trace.head >= TRACE_SIZE) {
      trace.dropped++;
    } else {
      struct sched_event *e = &trace.ev[trace.tail % TRACE_SIZE];
      e->tick = ticks;
      e->time = r_time();
      e->cpu = cpu;
      e->type = type;
      e->pid = p ? p->pid : 0;
      e->arg = arg;
      e->pad = 0;
      trace.tail++;
    }
  }
  release(&trace.lock);
  pop_off();
}

//
// Initialization.
//

void
sched_init(void)
{
  initlock(&trace.lock, "schedtrace");
  if (cur_policy->init)
    cur_policy->init();
}

// Called by every hart before it enters scheduler().
void
sched_cpu_online(void)
{
  __atomic_fetch_add(&ncpu_online, 1, __ATOMIC_RELAXED);
}

int
sched_ncpu(void)
{
  return __atomic_load_n(&ncpu_online, __ATOMIC_RELAXED);
}

void
sched_get_params(struct sched_params *out)
{
  memset(out, 0, sizeof(*out));
  safestrcpy(out->policy, cur_policy->name, sizeof(out->policy));
  out->ncpu = sched_ncpu();
  out->tick_interval = TICK_INTERVAL;
  if (cur_policy->params)
    cur_policy->params(out);
}

// Reset scheduling state of a newly allocated process.
// Called with p->lock held, before it first becomes RUNNABLE.
void
sched_proc_init(struct proc *p, struct proc *parent)
{
  struct sched_params sp;

  sched_get_params(&sp);
  memset(&p->se, 0, sizeof(p->se));
  memset(&p->acct, 0, sizeof(p->acct));
  p->se.prio = sp.prio_default;
  p->se.base_prio = sp.prio_default;
  p->se.slice_left = sp.timeslice;
  p->se.cpu_hint = -1;
  p->acct.last_cpu = -1;
  p->acct.ctime = ticks;
  if (cur_policy->proc_init)
    cur_policy->proc_init(p, parent);
}

//
// State transitions.
//

// Ask cpus running something that newp should preempt to reschedule
// at their next tick.
static void
check_preempt(struct proc *newp)
{
  if (cur_policy->should_preempt == 0)
    return;
  for (int i = 0; i < NCPU; i++) {
    struct proc *cur = __atomic_load_n(&cpus[i].proc, __ATOMIC_RELAXED);
    if (cur && cur != newp && cur_policy->should_preempt(cur, newp))
      __atomic_store_n(&cpus[i].need_resched, 1, __ATOMIC_RELAXED);
  }
}

// Make p RUNNABLE and hand it to the policy.
// Caller must hold p->lock.
void
sched_make_runnable(struct proc *p, int flags)
{
  if (!holding(&p->lock))
    panic("sched_make_runnable");

  p->state = RUNNABLE;
  p->acct.rq_since = ticks;
  if (flags == ENQ_NEW)
    sched_trace(EV_NEW, p, 0);
  else if (flags == ENQ_WAKEUP)
    sched_trace(EV_WAKE, p, 0);
  cur_policy->enqueue(p, flags);
  check_preempt(p);
}

// Give up the cpu, staying RUNNABLE.
// flags is ENQ_PREEMPT (involuntary) or ENQ_YIELD (voluntary).
void
sched_yield(int flags)
{
  struct proc *p = myproc();

  acquire(&p->lock);
  if (flags == ENQ_PREEMPT) {
    p->acct.npreempt++;
    mycpu()->stat.preempts++;
    sched_trace(EV_PREEMPT, p, 0);
  } else {
    sched_trace(EV_YIELD, p, 0);
  }
  sched_make_runnable(p, flags);
  sched();
  release(&p->lock);
}

// Timer interrupt on this cpu. Called from usertrap()/kerneltrap()
// with interrupts off.
void
sched_clock(void)
{
  struct cpu *c = mycpu();
  struct proc *p = c->proc;
  int resched;

  if (p == 0) {
    c->stat.idle_ticks++;
    return;
  }
  c->stat.busy_ticks++;

  acquire(&p->lock);
  if (p->state != RUNNING) {
    release(&p->lock);
    return;
  }
  p->acct.runticks++;
  resched = cur_policy->tick(p);
  if (__atomic_load_n(&c->need_resched, __ATOMIC_RELAXED))
    resched = 1;
  release(&p->lock);

  if (resched)
    sched_yield(ENQ_PREEMPT);
}

// Called on cpu 0 once per tick, with no locks held.
void
sched_periodic(uint64 now)
{
  if (cur_policy->periodic)
    cur_policy->periodic(now);
}

//
// The scheduler loop. Each cpu calls scheduler() after setting itself up.
// scheduler() never returns. It loops, doing:
//  - ask the policy for a process to run.
//  - swtch to start running that process.
//  - eventually that process transfers control
//    via swtch back to the scheduler.
//
void
scheduler(void)
{
  struct proc *p;
  struct cpu *c = mycpu();
  int id = cpuid();
  int stolen, victim;
  int bounced = 0; // consecutive picks handed back because of cpupin()

  c->proc = 0;
  for (;;) {
    // The most recent process to run may have had interrupts
    // turned off; enable them to avoid a deadlock if all
    // processes are waiting. Then turn them back off
    // to avoid a possible race between an interrupt
    // and wfi.
    intr_on();
    intr_off();

    stolen = 0;
    p = cur_policy->pick_next(id);
    if (p == 0 && cur_policy->steal) {
      victim = -1;
      p = cur_policy->steal(id, &victim);
      stolen = (p != 0);
    }
    if (p == 0) {
      if (cur_policy->idle && cur_policy->idle(id))
        continue;
      // nothing to run; stop running on this core until an interrupt.
      asm volatile("wfi");
      continue;
    }

    acquire(&p->lock);
    if (p->state != RUNNABLE) {
      // Another cpu got it first (scan-based policies), or a policy bug.
      release(&p->lock);
      continue;
    }

    // cpupin() (task 1, kalloctest/rwlktest): a process pinned to another
    // cpu must not run here. orig and percpu already honor p->pincpu when
    // they pick; for the global-queue policies (rr, prio, mlfq) the
    // framework hands the process back to the policy, so that the pinned
    // cpu can pick it. It stays RUNNABLE and keeps its rq_since, so its
    // waiting time is still counted. After NPROC hand-backs in a row
    // (nothing else runnable here) wait for an interrupt instead of
    // spinning on the queue lock.
    if (p->pincpu && p->pincpu != c) {
      cur_policy->enqueue(p, ENQ_YIELD);
      release(&p->lock);
      if (++bounced >= NPROC) {
        bounced = 0;
        asm volatile("wfi");
      }
      continue;
    }
    bounced = 0;

    // Switch to chosen process.  It is the process's job
    // to release its lock and then reacquire it
    // before jumping back to us.
    if (stolen) {
      c->stat.steals++;
      sched_trace(EV_STEAL, p, victim);
    }
    if (p->acct.last_cpu >= 0 && p->acct.last_cpu != id)
      p->acct.migrations++;
    if (p->acct.nsched == 0)
      p->acct.first_run = ticks;
    p->acct.nsched++;
    p->acct.waitticks += ticks - p->acct.rq_since;
    p->acct.last_cpu = id;
    c->stat.picks++;
    c->need_resched = 0;
    sched_trace(EV_RUN, p, 0);

    p->state = RUNNING;
    c->proc = p;
    swtch(&c->context, &p->context);

    // Don't re-enable interrupts on release.
    mycpu()->intena = 0;

    // Process is done running for now.
    // It should have changed its p->state before coming back.
    c->proc = 0;
    release(&p->lock);
  }
}

//
// Run-queue lock helpers. Policies should use these for their queue locks
// so that lock contention is counted in cpustat.rq_spins.
//

void
rq_lock(struct spinlock *lk)
{
  uint64 spins = acquire_count(lk);
  mycpu()->stat.rq_spins += spins;
}

void
rq_unlock(struct spinlock *lk)
{
  release(lk);
}

// Try once to acquire lk. Return 1 on success.
int
rq_trylock(struct spinlock *lk)
{
  return tryacquire(lk);
}

//
// Observation system calls.
//

static void
fill_pinfo(struct proc *p, struct pinfo *pi)
{
  memset(pi, 0, sizeof(*pi));
  pi->pid = p->pid;
  pi->state = p->state;
  pi->prio = p->se.prio;
  pi->base_prio = p->se.base_prio;
  pi->level = p->se.level;
  pi->last_cpu = p->acct.last_cpu;
  pi->runticks = p->acct.runticks;
  pi->waitticks = p->acct.waitticks;
  if (p->state == RUNNABLE)
    pi->waitticks += ticks - p->acct.rq_since;
  pi->nsched = p->acct.nsched;
  pi->npreempt = p->acct.npreempt;
  pi->migrations = p->acct.migrations;
  pi->ctime = p->acct.ctime;
  pi->first_run = p->acct.first_run;
  safestrcpy(pi->name, p->name, sizeof(pi->name));
}

// int getpinfo(int pid, struct pinfo *buf, int n)
// pid == 0: all processes (up to n); otherwise only that process.
// Returns the number of entries written, or -1.
uint64
sys_getpinfo(void)
{
  int pid, n, cnt = 0;
  uint64 buf;
  struct pinfo pi;
  struct proc *p;

  argint(0, &pid);
  argaddr(1, &buf);
  argint(2, &n);
  if (n < 0 || pid < 0)
    return -1;

  for (p = proc; p < &proc[NPROC] && cnt < n; p++) {
    acquire(&p->lock);
    if (p->state == UNUSED || (pid != 0 && p->pid != pid)) {
      release(&p->lock);
      continue;
    }
    fill_pinfo(p, &pi);
    release(&p->lock);
    if (copyout(myproc()->pagetable, myproc()->sz, buf + cnt * sizeof(pi),
                (char *)&pi, sizeof(pi)) < 0)
      return -1;
    cnt++;
    if (pid != 0)
      break;
  }
  if (pid != 0 && cnt == 0)
    return -1;
  return cnt;
}

// int getschedstat(struct cpustat *buf, int n)
// Returns the number of online cpus written.
uint64
sys_getschedstat(void)
{
  uint64 buf;
  int n, i;
  struct cpustat cs;

  argaddr(0, &buf);
  argint(1, &n);
  if (n < 0)
    return -1;
  if (n > sched_ncpu())
    n = sched_ncpu();
  for (i = 0; i < n; i++) {
    cs = cpus[i].stat; // racy snapshot; counters only grow
    if (copyout(myproc()->pagetable, myproc()->sz, buf + i * sizeof(cs),
                (char *)&cs, sizeof(cs)) < 0)
      return -1;
  }
  return n;
}

// int getschedparams(struct sched_params *out)
uint64
sys_getschedparams(void)
{
  uint64 buf;
  struct sched_params sp;

  argaddr(0, &buf);
  sched_get_params(&sp);
  if (copyout(myproc()->pagetable, myproc()->sz, buf, (char *)&sp, sizeof(sp)) <
      0)
    return -1;
  return 0;
}

// int schedtrace(struct sched_event *buf, int n)
// Move up to n events out of the trace buffer. Returns the number moved.
uint64
sys_schedtrace(void)
{
  uint64 buf;
  int n, cnt = 0;
  struct sched_event tmp[16];

  argaddr(0, &buf);
  argint(1, &n);
  if (n < 0)
    return -1;

  while (cnt < n) {
    int k = 0;
    acquire(&trace.lock);
    while (k < NELEM(tmp) && cnt + k < n && trace.head != trace.tail) {
      tmp[k++] = trace.ev[trace.head % TRACE_SIZE];
      trace.head++;
    }
    release(&trace.lock);
    if (k == 0)
      break;
    if (copyout(myproc()->pagetable, myproc()->sz, buf + cnt * sizeof(tmp[0]),
                (char *)tmp, k * sizeof(tmp[0])) < 0)
      return -1;
    cnt += k;
  }
  return cnt;
}

// int schedtrace_ctl(int cmd)
uint64
sys_schedtrace_ctl(void)
{
  int cmd;
  uint64 r = 0;

  argint(0, &cmd);
  acquire(&trace.lock);
  switch (cmd) {
  case TRACE_OFF:
    trace.on = 0;
    break;
  case TRACE_ON:
    trace.head = trace.tail = 0;
    trace.dropped = 0;
    trace.on = 1;
    break;
  case TRACE_DROPPED:
    r = trace.dropped;
    break;
  default:
    r = -1;
  }
  release(&trace.lock);
  return r;
}

// int setpriority(int pid, int prio)
uint64
sys_setpriority(void)
{
  int pid, prio, r = -1;
  struct proc *p;

  argint(0, &pid);
  argint(1, &prio);
  if (cur_policy->setprio == 0)
    return -1;

  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state != UNUSED && p->pid == pid) {
      r = cur_policy->setprio(p, prio);
      if (r == 0) {
        sched_trace(EV_PRIO, p, p->se.prio);
        if (p->state == RUNNABLE)
          check_preempt(p);
      }
      release(&p->lock);
      break;
    }
    release(&p->lock);
  }
  // The caller may have lowered its own priority: re-evaluate at the
  // next tick.
  if (r == 0 && pid == myproc()->pid && cur_policy->should_preempt) {
    push_off();
    mycpu()->need_resched = 1;
    pop_off();
  }
  return r;
}

// int getpriority(int pid)
uint64
sys_getpriority(void)
{
  int pid, r = -1;
  struct proc *p;

  argint(0, &pid);
  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state != UNUSED && p->pid == pid) {
      r = p->se.prio;
      release(&p->lock);
      break;
    }
    release(&p->lock);
  }
  return r;
}
