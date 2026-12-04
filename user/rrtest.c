// rrtest: L2 tests for round-robin scheduling (run with CPUS=1).
// See doc/testing.md. Expectations are computed from getschedparams(),
// so the tests work for any TIMESLICE.
//
//   rrtest           run all tests
//   rrtest <name>    run test <name>

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"

#define MAXEV 8192
static struct sched_event ev[MAXEV];

#define NCHILD 4

static int deadline;

static int
cpu_child(int i)
{
  while (uptime() < deadline)
    burn(50);
  return (int)self_runticks();
}

static void
need_one_cpu(void)
{
  CHECK(params()->ncpu == 1, "rrtest needs CPUS=1 (ncpu=%d)", params()->ncpu);
}

// Is pid one of pids[0..n-1]?
static int
member(int pid, int *pids, int n)
{
  for (int i = 0; i < n; i++)
    if (pids[i] == pid)
      return 1;
  return 0;
}

// Run NCHILD cpu-bound children (plus optional extra children made by
// extra()) for `ticks` ticks with tracing on. Returns the number of events.
static int
traced_run(int ticks, int *pids, int (*extra)(int), int *xpid)
{
  trace_start();
  deadline = uptime() + ticks;
  CHECK(spawn(NCHILD, cpu_child, pids) == NCHILD, "spawn");
  int nx = 0;
  if (extra) {
    CHECK(spawn(1, extra, xpid) == 1, "spawn extra");
    nx = 1;
  }
  CHECK(reap(NCHILD + nx, 0, 0) == NCHILD + nx, "reap");
  int n = trace_stop(ev, MAXEV);
  CHECK(n > 0, "trace empty or dropped events (n=%d)", n);
  CHECK(trace_check_runs(ev, n) == 0, "run intervals inconsistent");
  return n;
}

// Every run interval that ends because the slice ran out lasts exactly
// one time slice.
static void
test_rr_slice(void)
{
  int pids[NCHILD];
  int ts = params()->timeslice;
  static int start[4096];
  int checked = 0;

  need_one_cpu();
  CHECK(ts >= 1, "timeslice %d", ts);
  int n = traced_run(10 * NCHILD * ts, pids, 0, 0);

  memset(start, 0xff, sizeof(start));
  for (int i = 0; i < n; i++) {
    int pid = ev[i].pid;
    if (!member(pid, pids, NCHILD))
      continue;
    if (ev[i].type == EV_RUN) {
      start[pid] = ev[i].tick;
    } else if (EV_IS_STOP(ev[i].type) && start[pid] >= 0) {
      int len = ev[i].tick - start[pid];
      if (ev[i].type == EV_PREEMPT) {
        CHECK(len == ts, "pid %d ran %d ticks before preemption, timeslice %d",
              pid, len, ts);
        checked++;
      } else {
        CHECK(len <= ts, "pid %d ran %d ticks (> timeslice %d)", pid, len, ts);
      }
      start[pid] = -1;
    }
  }
  CHECK(checked >= 2 * NCHILD, "only %d preemptions observed", checked);
}

// Identical cpu-bound processes get (almost) the same cpu time.
static void
test_rr_fair(void)
{
  int pids[NCHILD], st[NCHILD];
  uint64 run[NCHILD];
  int ts = params()->timeslice;

  need_one_cpu();
  deadline = uptime() + 10 * NCHILD * ts;
  CHECK(spawn(NCHILD, cpu_child, pids) == NCHILD, "spawn");
  CHECK(reap(NCHILD, pids, st) == NCHILD, "reap");

  int min = st[0], max = st[0];
  for (int i = 0; i < NCHILD; i++) {
    run[i] = st[i];
    if (st[i] < min)
      min = st[i];
    if (st[i] > max)
      max = st[i];
  }
  int j = jain_index(run, NCHILD);
  CHECK(j >= 950, "Jain index %d/1000 (runticks %d..%d)", j, min, max);
  CHECK(max - min <= 2 * ts, "runticks range %d..%d exceeds 2 slices", min,
        max);
}

// Strict round-robin order: once every child has run, the sequence of
// runs repeats with period NCHILD (each child runs exactly once between
// two runs of another).
static void
test_rr_order(void)
{
  int pids[NCHILD];
  static int seq[2048];
  int m = 0;
  int ts = params()->timeslice;

  need_one_cpu();
  int n = traced_run(12 * NCHILD * ts, pids, 0, 0);

  // Runs of the children, from the moment all of them have started until
  // the first one exits.
  int started = 0;
  static uchar seen[4096];
  memset(seen, 0, sizeof(seen));
  for (int i = 0; i < n && m < NELEM(seq); i++) {
    int pid = ev[i].pid;
    if (!member(pid, pids, NCHILD))
      continue;
    if (ev[i].type == EV_EXIT)
      break;
    if (ev[i].type != EV_RUN)
      continue;
    if (!seen[pid]) {
      seen[pid] = 1;
      started++;
    }
    if (started == NCHILD)
      seq[m++] = pid;
  }
  CHECK(m >= 3 * NCHILD,
        "only %d runs after all children started (some never ran?)", m);
  for (int i = NCHILD; i < m; i++)
    CHECK(seq[i] == seq[i - NCHILD],
          "run %d is pid %d, expected pid %d (not round robin)", i, seq[i],
          seq[i - NCHILD]);
}

// Sleeps, then computes for one slice plus one tick, so that it goes to
// sleep in the middle of a slice (with ts - 1 ticks left). A policy that
// does not give it a fresh slice on wakeup is then caught: its first run
// after waking would be shorter than a slice.
static int
sleeper_child(int i)
{
  int ts = params()->timeslice;
  while (uptime() < deadline) {
    pause(1);
    spin_ticks(ts + 1);
  }
  return 0;
}

// A process that wakes up from sleep gets a full time slice, not what was
// left of its previous one.
static void
test_rr_sleep_reset(void)
{
  int pids[NCHILD], xpid;
  int ts = params()->timeslice;
  int start = -1, woke = 0, checked = 0;

  need_one_cpu();
  int n = traced_run(16 * NCHILD * ts, pids, sleeper_child, &xpid);

  for (int i = 0; i < n; i++) {
    if (ev[i].pid != xpid)
      continue;
    if (ev[i].type == EV_WAKE) {
      woke = 1;
    } else if (ev[i].type == EV_RUN) {
      start = ev[i].tick;
    } else if (ev[i].type == EV_PREEMPT && start >= 0) {
      if (woke) {
        // First preemption after a wakeup.
        CHECK(ev[i].tick - start == ts,
              "after waking up, pid %d ran %d ticks before preemption "
              "(timeslice %d)",
              xpid, (int)(ev[i].tick - start), ts);
        checked++;
      }
      woke = 0;
      start = -1;
    } else if (EV_IS_STOP(ev[i].type)) {
      start = -1;
    }
  }
  CHECK(checked >= 2, "only %d post-wakeup slices observed", checked);
}

struct test {
  char *name;
  void (*fn)(void);
} tests[] = {
  {"rr_slice", test_rr_slice},
  {"rr_fair", test_rr_fair},
  {"rr_order", test_rr_order},
  {"rr_sleep_reset", test_rr_sleep_reset},
};

int
main(int argc, char *argv[])
{
  char *only = argc > 1 ? argv[1] : 0;
  int run = 0, ok = 0;

  printf("rrtest: policy=%s ncpu=%d timeslice=%d\n", params()->policy,
         params()->ncpu, params()->timeslice);
  for (int i = 0; i < NELEM(tests); i++) {
    if (only && strcmp(tests[i].name, only) != 0)
      continue;
    run++;
    ok += run_test(tests[i].name, tests[i].fn);
  }
  if (ok == run)
    printf("rrtest: ALL %d TESTS PASSED\n", run);
  else
    printf("rrtest: %d/%d tests passed\n", ok, run);
  exit(ok == run ? 0 : 1);
}
