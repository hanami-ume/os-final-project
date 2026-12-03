// prtest: L2 tests for priority scheduling (run with CPUS=1).
// See doc/testing.md. Expectations are computed from getschedparams()
// (priority range, time slice, aging interval, preemptive or not), so the
// tests work for any setting of those parameters.
//
//   prtest           run all tests that apply to the current parameters
//   prtest <name>    run test <name>
//
// Test setup: the test process gives itself the highest priority so that
// it is never delayed by its children, forks the children, sets their
// priorities while they are blocked on a pipe (the "gate"), then opens the
// gate so that they all become RUNNABLE at the same moment, and waits.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"

#define MAXEV 8192
static struct sched_event ev[MAXEV];

#define MAXCHILD 8

static int gate[2], ready[2];
static int deadline; // for children that compute until a given tick
static int work;     // cpu ticks for children that compute a fixed amount

static void
need_prio(void)
{
  struct sched_params *sp = params();

  CHECK(sp->ncpu == 1, "prtest needs CPUS=1 (ncpu=%d)", sp->ncpu);
  CHECK(sp->prio_max > sp->prio_min, "policy has no priority range");
  CHECK(setpriority(getpid(), sp->prio_min) == 0,
        "setpriority not supported by policy %s", sp->policy);
}

// Tell the test we no longer hold the gate's write end, then block until
// the test opens the gate (closes the last write end).
static void
wait_gate(void)
{
  char c = 'r';
  close(gate[1]);
  close(ready[0]);
  write(ready[1], &c, 1);
  close(ready[1]);
  read(gate[0], &c, 1);
  close(gate[0]);
}

static int
fixed_child(int i)
{
  wait_gate();
  spin_ticks(work);
  return 0;
}

static int
until_child(int i)
{
  wait_gate();
  while (uptime() < deadline)
    burn(50);
  return 0;
}

// Fork n children running fns[i], give child i priority prios[i] while
// they wait at the gate, start tracing and open the gate. Then wait for
// all of them and return the number of trace events. If late is set, the
// priorities are set right after the gate opens instead, when the
// children are already RUNNABLE (queued). statuses (may be 0) receives
// the children's exit statuses.
static int
gated_run(int n, int (**fns)(int), int *prios, int *pids, int late,
          int *statuses)
{
  char c;
  CHECK(pipe(gate) == 0 && pipe(ready) == 0, "pipe");
  for (int i = 0; i < n; i++) {
    int pid = fork();
    CHECK(pid >= 0, "fork");
    if (pid == 0)
      exit(fns[i](i));
    pids[i] = pid;
  }
  // Wait until every child has closed its copy of the gate's write end.
  close(ready[1]);
  for (int i = 0; i < n; i++)
    CHECK(read(ready[0], &c, 1) == 1, "child %d did not reach the gate", i);
  close(ready[0]);
  if (!late)
    for (int i = 0; i < n; i++)
      CHECK(setpriority(pids[i], prios[i]) == 0, "setpriority(%d, %d)", pids[i],
            prios[i]);
  close(gate[0]);
  trace_start();
  close(gate[1]); // all children wake up now
  // We have the highest priority, so the children are still waiting.
  if (late)
    for (int i = 0; i < n; i++)
      CHECK(setpriority(pids[i], prios[i]) == 0, "setpriority(%d, %d)", pids[i],
            prios[i]);
  CHECK(reap(n, pids, statuses) == n, "reap");
  int nev = trace_stop(ev, MAXEV);
  CHECK(nev > 0, "trace empty or dropped events (n=%d)", nev);
  CHECK(trace_check_runs(ev, nev) == 0, "run intervals inconsistent");
  return nev;
}

// Index of the first event of `type` for pid at or after event `from`,
// or -1.
static int
find(int nev, int from, int pid, int type)
{
  for (int i = from; i < nev; i++)
    if (ev[i].pid == pid && ev[i].type == type)
      return i;
  return -1;
}

static int
index_of(int pid, int *pids, int n)
{
  for (int i = 0; i < n; i++)
    if (pids[i] == pid)
      return i;
  return -1;
}

// Higher-priority processes run first, and a lower-priority process does
// not run at all while a higher-priority one is runnable. The children
// are forked lowest priority first, so FIFO order would be wrong.
static void
test_prio_order(void)
{
  struct sched_params *sp = params();
  int pids[3], prios[3];
  int (*fns[3])(int) = {fixed_child, fixed_child, fixed_child};
  int gap = (sp->prio_max - sp->prio_min) / 2;

  need_prio();
  CHECK(gap >= 1, "priority range too small");
  prios[0] = sp->prio_max;       // forked first, lowest priority
  prios[1] = sp->prio_min + gap; // middle
  prios[2] = sp->prio_min;       // forked last, highest priority
  // With aging, a waiting process climbs one level per aging interval; it
  // must not catch up with the process ahead of it during the test.
  work = 10;
  if (sp->aging_interval > 0 && work > gap * sp->aging_interval / 3)
    work = gap * sp->aging_interval / 3;
  CHECK(work >= 2, "aging interval %d too short for this test",
        sp->aging_interval);

  int nev = gated_run(3, fns, prios, pids, 0, 0);

  // The highest-priority process is never preempted: nothing of equal or
  // higher priority is waiting (an end of slice is not a reason to switch).
  int npre = 0;
  for (int i = 0; i < nev; i++)
    if (ev[i].pid == pids[2] && ev[i].type == EV_PREEMPT)
      npre++;
  CHECK(npre == 0,
        "pid %d (prio %d) was preempted %d time(s) although only lower "
        "priorities were waiting",
        pids[2], prios[2], npre);

  // Expected order: pids[2], pids[1], pids[0].
  for (int k = 2; k > 0; k--) {
    int hi = pids[k], lo = pids[k - 1];
    int hi_exit = find(nev, 0, hi, EV_EXIT);
    int lo_run = find(nev, 0, lo, EV_RUN);
    CHECK(hi_exit >= 0 && lo_run >= 0, "missing events for pid %d/%d", hi, lo);
    CHECK(lo_run > hi_exit,
          "pid %d (prio %d) ran before pid %d (prio %d) finished", lo,
          prios[k - 1], hi, prios[k]);
  }
}

// setpriority() on a RUNNABLE (queued) process takes effect: the process
// is scheduled according to its new priority.
static void
test_prio_requeue(void)
{
  struct sched_params *sp = params();
  int pids[2], prios[2];
  int (*fns[2])(int) = {fixed_child, fixed_child};
  int gap = (sp->prio_max - sp->prio_min) / 2;

  need_prio();
  CHECK(gap >= 1, "priority range too small");
  // Both are queued at the default priority, pids[0] first; then pids[0]
  // is moved down and pids[1] up.
  prios[0] = sp->prio_max;
  prios[1] = sp->prio_min + gap;
  work = 10;
  if (sp->aging_interval > 0 && work > gap * sp->aging_interval / 3)
    work = gap * sp->aging_interval / 3;
  CHECK(work >= 2, "aging interval %d too short for this test",
        sp->aging_interval);
  int nev = gated_run(2, fns, prios, pids, 1, 0);

  int hi_exit = find(nev, 0, pids[1], EV_EXIT);
  int lo_run = find(nev, 0, pids[0], EV_RUN);
  CHECK(hi_exit >= 0 && lo_run >= 0, "missing events");
  CHECK(lo_run > hi_exit,
        "pid %d (priority changed to %d while queued) ran before pid %d "
        "(changed to %d) finished",
        pids[0], prios[0], pids[1], prios[1]);
}

// Processes of equal priority share the cpu round-robin, one time slice
// each. With aging, a process that waits (n-1) slices for its turn must
// not be aged past the others, so n is chosen with (n-1)*ts < aging.
static void
test_prio_rr_equal(void)
{
  struct sched_params *sp = params();
  int pids[3], prios[3];
  int (*fns[3])(int) = {until_child, until_child, until_child};
  int ts = sp->timeslice, a = sp->aging_interval;
  static int start[4096];
  static int seq[512];
  int m = 0, started = 0, checked = 0;
  static uchar seen[4096];

  need_prio();
  int n = 3;
  if (a > 0 && (n - 1) * ts >= a)
    n = 2;
  CHECK(a == 0 || (n - 1) * ts < a,
        "aging interval %d not longer than the timeslice %d", a, ts);
  for (int i = 0; i < n; i++)
    prios[i] = sp->prio_default;
  deadline = uptime() + 12 * n * ts;
  int nev = gated_run(n, fns, prios, pids, 0, 0);

  memset(start, 0xff, sizeof(start));
  memset(seen, 0, sizeof(seen));
  for (int i = 0; i < nev; i++) {
    int pid = ev[i].pid;
    if (index_of(pid, pids, n) < 0)
      continue;
    if (ev[i].type == EV_EXIT)
      break;
    if (ev[i].type == EV_RUN) {
      start[pid] = ev[i].tick;
      if (!seen[pid]) {
        seen[pid] = 1;
        started++;
      }
      if (started == n && m < NELEM(seq))
        seq[m++] = pid;
    } else if (ev[i].type == EV_PREEMPT && start[pid] >= 0) {
      int len = ev[i].tick - start[pid];
      CHECK(len == ts, "pid %d ran %d ticks before preemption, timeslice %d",
            pid, len, ts);
      checked++;
      start[pid] = -1;
    }
  }
  CHECK(m >= 3 * n, "only %d runs after all children started", m);
  CHECK(checked >= 2 * n, "only %d preemptions observed", checked);
  for (int i = n; i < m; i++)
    CHECK(seq[i] == seq[i - n],
          "run %d is pid %d, expected pid %d (equal priorities should take "
          "turns)",
          i, seq[i], seq[i - n]);
}

// High-priority process for the preemption tests: it keeps going to
// sleep and waking up (pause() wakes it at every tick) while a
// low-priority process computes.
static int
waker_child(int i)
{
  wait_gate();
  for (int k = 0; k < 6; k++) {
    pause(3);
    spin_ticks(1);
  }
  return 0;
}

struct wake_stats {
  int wakes;
  int max_latency;   // in time units: longest WAKE -> RUN of the waker
  int nlate;         // wakeups that waited >= half a tick
  int lo_short;      // low-priority runs preempted before their slice ended
  int lo_bad_length; // low-priority runs preempted mid-slice (by ticks)
};

// Low-priority child computes until the waker is done; the waker wakes up
// repeatedly. Collect what happened to both.
static void
wake_run(struct wake_stats *ws)
{
  struct sched_params *sp = params();
  int pids[2], prios[2];
  int (*fns[2])(int) = {until_child, waker_child};
  int ts = sp->timeslice;
  int half = sp->tick_interval / 2;

  prios[0] = sp->prio_max;
  prios[1] = sp->prio_min;
  deadline = uptime() + 6 * 6 + 10;
  int nev = gated_run(2, fns, prios, pids, 0, 0);
  int lo = pids[0], hi = pids[1];

  memset(ws, 0, sizeof(*ws));
  uint64 wake_time = 0;
  int waking = 0, lo_start = -1;
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    if (e->pid == hi && e->type == EV_EXIT)
      break; // after this, lo runs alone
    if (e->pid == hi && e->type == EV_WAKE) {
      wake_time = e->time;
      waking = 1;
    } else if (e->pid == hi && e->type == EV_RUN && waking) {
      int lat = e->time - wake_time;
      ws->wakes++;
      if (lat > ws->max_latency)
        ws->max_latency = lat;
      if (lat >= half)
        ws->nlate++;
      waking = 0;
    } else if (e->pid == lo && e->type == EV_RUN) {
      lo_start = e->tick;
    } else if (e->pid == lo && e->type == EV_PREEMPT && lo_start >= 0) {
      int len = e->tick - lo_start;
      if (len < ts)
        ws->lo_short++;
      if (len < ts || len % ts != 0)
        ws->lo_bad_length++;
      lo_start = -1;
    }
  }
  CHECK(ws->wakes >= 6, "only %d wakeups of the high-priority process",
        ws->wakes);
}

// Preemptive: a high-priority process that wakes up gets the cpu at once
// (within the same tick), cutting the low-priority process's slice short.
static void
test_prio_preempt(void)
{
  struct sched_params *sp = params();
  struct wake_stats ws;

  need_prio();
  CHECK(sp->preemptive, "needs a preemptive policy (PREEMPT=1)");
  wake_run(&ws);
  CHECK(ws.nlate == 0,
        "%d of %d wakeups of the high-priority process waited >= half a "
        "tick (max %d.%d ticks)",
        ws.nlate, ws.wakes, ws.max_latency / sp->tick_interval,
        ws.max_latency * 10 / sp->tick_interval % 10);
  if (sp->timeslice >= 2)
    CHECK(ws.lo_short > 0,
          "the low-priority process was never preempted before the end of "
          "its slice");
}

// Non-preemptive: a high-priority process that wakes up waits until the
// running low-priority process's slice ends.
static void
test_prio_nonpreempt(void)
{
  struct sched_params *sp = params();
  struct wake_stats ws;

  need_prio();
  CHECK(!sp->preemptive, "needs a non-preemptive policy (PREEMPT=0)");
  wake_run(&ws);
  CHECK(ws.lo_bad_length == 0,
        "the low-priority process was preempted in the middle of its slice "
        "%d time(s)",
        ws.lo_bad_length);
  if (sp->timeslice >= 2)
    CHECK(ws.nlate > 0,
          "the high-priority process never waited for the end of a slice "
          "(%d wakeups); is it preempting?",
          ws.wakes);
}

// Static priorities: a low-priority process does not run at all while a
// high-priority one computes.
static void
test_prio_starve(void)
{
  struct sched_params *sp = params();
  int pids[2], prios[2];
  int (*fns[2])(int) = {until_child, fixed_child};

  need_prio();
  CHECK(sp->aging_interval == 0, "needs static priorities (AGING_INTERVAL=0)");
  prios[0] = sp->prio_min;
  prios[1] = sp->prio_max;
  deadline = uptime() + 30;
  work = 1;
  int nev = gated_run(2, fns, prios, pids, 0, 0);

  int hi_exit = find(nev, 0, pids[0], EV_EXIT);
  int lo_run = find(nev, 0, pids[1], EV_RUN);
  CHECK(hi_exit >= 0 && lo_run >= 0, "missing events");
  CHECK(lo_run > hi_exit,
        "low-priority pid %d ran while high-priority pid %d was computing "
        "(no aging configured)",
        pids[1], pids[0]);
}

// Computes, then exits with its current priority (as seen while running).
static int
report_child(int i)
{
  wait_gate();
  spin_ticks(work);
  return getpriority(getpid());
}

// Aging: a low-priority process waiting behind a high-priority one climbs
// one level per aging interval and eventually runs, before the
// high-priority process finishes.
static void
test_prio_aging(void)
{
  struct sched_params *sp = params();
  int pids[2], prios[2], st[2];
  int (*fns[2])(int) = {until_child, report_child};
  int a = sp->aging_interval, ts = sp->timeslice;
  int d = sp->prio_max - sp->prio_min < 3 ? sp->prio_max - sp->prio_min : 3;

  need_prio();
  CHECK(a > 0, "needs aging (AGING_INTERVAL > 0)");
  // The first climb happens at most 2a ticks after it starts waiting,
  // then one per a ticks; once level with the high-priority process it
  // runs at the end of that process's slice.
  int bound = (d + 1) * a + ts + 2;
  prios[0] = sp->prio_min;
  prios[1] = sp->prio_min + d;
  deadline = uptime() + bound + 4 * ts + 20;
  work = 1;
  int nev = gated_run(2, fns, prios, pids, 0, st);
  int hi = pids[0], lo = pids[1];

  // The trace starts when the gate opens: both children are RUNNABLE (or
  // about to be) from then on.
  int lo_wake = 0;
  int lo_run = find(nev, 0, lo, EV_RUN);
  int hi_exit = find(nev, 0, hi, EV_EXIT);
  CHECK(lo_run >= 0 && hi_exit >= 0, "missing events");
  CHECK(lo_run < hi_exit,
        "low-priority pid %d never ran while pid %d computed for %d ticks "
        "(aging interval %d)",
        lo, hi, deadline - (int)ev[lo_wake].tick, a);
  int waited = ev[lo_run].tick - ev[lo_wake].tick;
  CHECK(waited <= bound,
        "low-priority pid %d waited %d ticks, expected at most %d (%d levels, "
        "aging interval %d)",
        lo, waited, bound, d, a);
  int raised = 0;
  for (int i = lo_wake; i < lo_run; i++)
    if (ev[i].pid == lo && ev[i].type == EV_PRIO)
      raised++;
  CHECK(raised >= d, "expected %d EV_PRIO (aging) events for pid %d, got %d", d,
        lo, raised);
  CHECK(st[1] == prios[1],
        "pid %d had priority %d while running, expected its base priority %d "
        "(aging should be undone once it runs)",
        lo, st[1], prios[1]);
}

static int
blocked_child(int i)
{
  wait_gate();
  return 0;
}

// setpriority/getpriority: valid and invalid arguments, other processes,
// and getpinfo agreeing with getpriority.
static void
test_prio_syscall(void)
{
  struct sched_params *sp = params();
  struct pinfo pi;
  int me = getpid();
  int mid = (sp->prio_min + sp->prio_max) / 2;

  need_prio();
  CHECK(setpriority(me, mid) == 0, "setpriority(self, %d) failed", mid);
  CHECK(getpriority(me) == mid, "getpriority(self) = %d, expected %d",
        getpriority(me), mid);
  CHECK(self_pinfo(&pi) == 0, "getpinfo");
  CHECK(pi.prio == mid && pi.base_prio == mid,
        "getpinfo: prio %d base_prio %d, expected %d", pi.prio, pi.base_prio,
        mid);

  CHECK(setpriority(me, sp->prio_min - 1) == -1,
        "setpriority(self, %d) (below range) should fail", sp->prio_min - 1);
  CHECK(setpriority(me, sp->prio_max + 1) == -1,
        "setpriority(self, %d) (above range) should fail", sp->prio_max + 1);
  CHECK(getpriority(me) == mid, "a failed setpriority changed the priority");
  CHECK(setpriority(100000, sp->prio_min) == -1,
        "setpriority on a nonexistent pid should fail");
  CHECK(getpriority(100000) == -1,
        "getpriority on a nonexistent pid should fail");

  // Another process (blocked, so it is SLEEPING) ...
  CHECK(pipe(gate) == 0 && pipe(ready) == 0, "pipe");
  int pid = fork();
  CHECK(pid >= 0, "fork");
  if (pid == 0)
    exit(blocked_child(0));
  close(gate[0]);
  close(ready[1]);
  CHECK(setpriority(pid, sp->prio_max) == 0, "setpriority(child) failed");
  CHECK(getpriority(pid) == sp->prio_max,
        "getpriority(child) = %d, expected %d", getpriority(pid), sp->prio_max);
  CHECK(pinfo_of(pid, &pi) == 0 && pi.base_prio == sp->prio_max,
        "getpinfo(child): base_prio %d, expected %d", pi.base_prio,
        sp->prio_max);
  CHECK(setpriority(pid, sp->prio_min) == 0, "setpriority(child) failed");
  CHECK(getpriority(pid) == sp->prio_min,
        "getpriority(child) = %d, expected %d", getpriority(pid), sp->prio_min);
  close(gate[1]);
  close(ready[0]);
  int st;
  CHECK(wait(&st) == pid && st == 0, "child failed");
}

struct test {
  char *name;
  void (*fn)(void);
  int (*applies)(struct sched_params *);
};

static int
always(struct sched_params *sp)
{
  return 1;
}
static int
if_preemptive(struct sched_params *sp)
{
  return sp->preemptive;
}
static int
if_nonpreemptive(struct sched_params *sp)
{
  return !sp->preemptive;
}
static int
if_static(struct sched_params *sp)
{
  return sp->aging_interval == 0;
}
static int
if_aging(struct sched_params *sp)
{
  return sp->aging_interval > 0;
}

struct test tests[] = {
  {"prio_order", test_prio_order, always},
  {"prio_requeue", test_prio_requeue, always},
  {"prio_rr_equal", test_prio_rr_equal, always},
  {"prio_preempt", test_prio_preempt, if_preemptive},
  {"prio_nonpreempt", test_prio_nonpreempt, if_nonpreemptive},
  {"prio_starve", test_prio_starve, if_static},
  {"prio_aging", test_prio_aging, if_aging},
  {"prio_syscall", test_prio_syscall, always},
};

int
main(int argc, char *argv[])
{
  struct sched_params *sp = params();
  char *only = argc > 1 ? argv[1] : 0;
  int run = 0, ok = 0;

  printf("prtest: policy=%s ncpu=%d prio=%d..%d default=%d timeslice=%d "
         "aging=%d preemptive=%d\n",
         sp->policy, sp->ncpu, sp->prio_min, sp->prio_max, sp->prio_default,
         sp->timeslice, sp->aging_interval, sp->preemptive);
  for (int i = 0; i < NELEM(tests); i++) {
    if (only ? strcmp(tests[i].name, only) != 0 : !tests[i].applies(sp))
      continue;
    run++;
    ok += run_test(tests[i].name, tests[i].fn);
  }
  if (ok == run)
    printf("prtest: ALL %d TESTS PASSED\n", run);
  else
    printf("prtest: %d/%d tests passed\n", ok, run);
  exit(ok == run ? 0 : 1);
}
