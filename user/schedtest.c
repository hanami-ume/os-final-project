// schedtest: L1 scheduler invariants. These must hold for every policy.
// See doc/testing.md.
//
//   schedtest           run all tests
//   schedtest <name>    run test <name> (exact match), or the tests
//                       whose name starts with <name>

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"

#define MAXEV 8192
static struct sched_event ev[MAXEV];

// The interface is usable and the parameters are sane.
static void
test_params(void)
{
  struct sched_params *sp = params();
  struct pinfo pi;
  static struct cpustat cs[64];

  CHECK(sp->policy[0] != 0, "empty policy name");
  CHECK(sp->ncpu >= 1 && sp->ncpu <= 64, "ncpu %d", sp->ncpu);
  CHECK(sp->tick_interval > 0, "tick_interval %d", sp->tick_interval);
  CHECK(sp->prio_min <= sp->prio_default && sp->prio_default <= sp->prio_max,
        "prio_default %d not in [%d, %d]", sp->prio_default, sp->prio_min,
        sp->prio_max);
  CHECK(sp->nlevels >= 0 && sp->nlevels <= SCHED_MAXLEVELS, "nlevels %d",
        sp->nlevels);
  CHECK(getschedstat(cs, 64) == sp->ncpu, "getschedstat != ncpu");

  CHECK(self_pinfo(&pi) == 0, "getpinfo(self) failed");
  CHECK(pi.pid == getpid(), "pinfo pid %d != %d", pi.pid, getpid());
  CHECK(pi.state == PS_RUNNING, "own state %d != RUNNING", pi.state);
  CHECK(pi.nsched >= 1, "own nsched %ld", pi.nsched);
  CHECK(pi.last_cpu >= 0 && pi.last_cpu < sp->ncpu, "last_cpu %d", pi.last_cpu);
  CHECK(strcmp(pi.name, "schedtest") == 0, "name '%s'", pi.name);
  CHECK(getpinfo(1000000, &pi, 1) == -1, "getpinfo(bad pid) should fail");
  CHECK(getpriority(getpid()) == pi.prio, "getpriority != pinfo.prio");
  CHECK(getpriority(1000000) == -1, "getpriority(bad pid) should fail");
}

// runticks follows the cpu time actually used.
static void
test_accounting(void)
{
  struct pinfo a, b;
  int t0, t1;

  // Busy: charged about as many ticks as elapsed (we are alone).
  self_pinfo(&a);
  t0 = uptime();
  spin_until(10);
  t1 = uptime();
  self_pinfo(&b);
  int run = b.runticks - a.runticks;
  CHECK(run >= (t1 - t0) - 2 && run <= (t1 - t0) + 2,
        "spun %d ticks but charged %d", t1 - t0, run);

  // Sleeping: charged (almost) nothing.
  self_pinfo(&a);
  pause(10);
  self_pinfo(&b);
  CHECK(b.runticks - a.runticks <= 1, "slept 10 ticks but charged %ld",
        b.runticks - a.runticks);
  CHECK(b.nsched > a.nsched, "nsched did not increase across a sleep");
}

// Idle cpus are counted as idle.
static void
test_cpustat(void)
{
  static struct cpustat a[64], b[64];
  int n = getschedstat(a, 64);
  uint64 idle = 0, picks = 0;

  pause(10);
  getschedstat(b, 64);
  for (int i = 0; i < n; i++) {
    idle += b[i].idle_ticks - a[i].idle_ticks;
    picks += b[i].picks - a[i].picks;
  }
  CHECK(idle >= 5 * n, "only %ld idle ticks on %d cpus over 10 ticks", idle, n);
  CHECK(picks >= 1, "no picks");
}

static int deadline;

static int
cpu_child(int i)
{
  while (uptime() < deadline)
    burn(100);
  return (int)self_runticks();
}

// Every runnable process makes progress (time-sliced policies).
static void
test_progress(void)
{
  struct sched_params *sp = params();
  int n = 2 * sp->ncpu + 1;
  int pids[32], st[32];

  if (sp->timeslice == 0) {
    printf("schedtest: progress skipped (policy is not time-sliced)\n");
    return;
  }
  deadline = uptime() + 10 * n * (sp->timeslice > 0 ? sp->timeslice : 1);
  CHECK(spawn(n, cpu_child, pids) == n, "spawn");
  CHECK(reap(n, pids, st) == n, "reap");
  for (int i = 0; i < n; i++)
    CHECK(st[i] > 0, "child %d (pid %d) never ran", i, pids[i]);
}

static int
grandchild_parent(int i)
{
  int pid = fork();
  if (pid == 0)
    exit(7);
  int xs = -1;
  if (pid < 0 || wait(&xs) != pid || xs != 7)
    return 200;
  return i;
}

static int
mixed_child(int i)
{
  switch (i % 3) {
  case 0:
    spin_ticks(1);
    return i;
  case 1:
    io_loop(2);
    return i;
  default:
    return grandchild_parent(i);
  }
}

// No process is lost: everything forked can be reaped, with the right
// exit status.
static void
test_no_lost_proc(void)
{
  int pids[20], st[20];

  for (int round = 0; round < 5; round++) {
    memset(st, 0xff, sizeof(st));
    CHECK(spawn(20, mixed_child, pids) == 20, "spawn round %d", round);
    CHECK(reap(20, pids, st) == 20, "reap round %d", round);
    for (int i = 0; i < 20; i++)
      CHECK(st[i] == i, "round %d child %d exit status %d", round, i, st[i]);
  }
  CHECK(wait(0) == -1, "unexpected extra child");
}

static void
kill_one(int sleeping)
{
  int fds[2];
  struct pinfo pi;

  // A sleeping child blocks reading an empty pipe. (pause() is not used:
  // every tick wakes all pause()ing processes to re-check the time, so they
  // are briefly RUNNABLE.)
  CHECK(pipe(fds) == 0, "pipe");
  int pid = fork();
  if (pid == 0) {
    char c;
    close(fds[1]);
    if (sleeping)
      read(fds[0], &c, 1);
    else
      for (;;)
        burn(100);
    exit(0);
  }
  pause(3);
  CHECK(pinfo_of(pid, &pi) == 0, "child vanished");
  if (sleeping)
    CHECK(pi.state == PS_SLEEPING, "child state %d, expected SLEEPING",
          pi.state);
  else
    CHECK(pi.state == PS_RUNNABLE || pi.state == PS_RUNNING,
          "child state %d, expected RUNNABLE/RUNNING", pi.state);
  CHECK(kill(pid) == 0, "kill");
  int xs;
  CHECK(wait(&xs) == pid, "wait");
  CHECK(xs == -1, "killed child exit status %d", xs);
  close(fds[0]);
  close(fds[1]);
}

static void
test_kill_sleeping(void)
{
  kill_one(1);
}

static void
test_kill_running(void)
{
  kill_one(0);
}

static int
first_index(int pid, int type, int from, int n)
{
  for (int i = from; i < n; i++)
    if (ev[i].pid == pid && ev[i].type == type)
      return i;
  return -1;
}

// The trace records the life cycle of a process in order.
static void
test_trace_events(void)
{
  int n, i;

  trace_start();
  int pid = fork();
  if (pid == 0) {
    pause(2);
    exit(0);
  }
  CHECK(wait(0) == pid, "wait");
  n = trace_stop(ev, MAXEV);
  CHECK(n > 0, "trace empty or dropped events (n=%d)", n);

  int seq[] = {EV_NEW, EV_RUN, EV_SLEEP, EV_WAKE, EV_RUN, EV_EXIT};
  char *names[] = {"NEW", "RUN", "SLEEP", "WAKE", "RUN", "EXIT"};
  i = 0;
  for (int k = 0; k < NELEM(seq); k++) {
    i = first_index(pid, seq[k], i, n);
    CHECK(i >= 0, "child pid %d: no %s event in order", pid, names[k]);
    i++;
  }
  CHECK(trace_check_runs(ev, n) == 0, "run intervals inconsistent");
}

static int
trace_cpu_child(int i)
{
  if (i % 3 == 2)
    io_loop(10);
  else
    while (uptime() < deadline)
      burn(100);
  return 0;
}

// No process ever runs on two cpus at once, and no cpu runs two
// processes at once.
static void
test_no_double_run(void)
{
  struct sched_params *sp = params();
  int nchild = 3 * sp->ncpu;
  int pids[64];

  trace_start();
  deadline = uptime() + 15;
  CHECK(spawn(nchild, trace_cpu_child, pids) == nchild, "spawn");
  CHECK(reap(nchild, 0, 0) == nchild, "reap");
  int n = trace_stop(ev, MAXEV);
  CHECK(n > 0, "trace empty or dropped events (n=%d)", n);
  CHECK(trace_check_runs(ev, n) == 0, "run intervals inconsistent");

  for (int k = 0; k < nchild; k++)
    CHECK(first_index(pids[k], EV_RUN, 0, n) >= 0, "child pid %d never ran",
          pids[k]);
}

struct test {
  char *name;
  void (*fn)(void);
} tests[] = {
  {"params", test_params},
  {"accounting", test_accounting},
  {"cpustat", test_cpustat},
  {"progress", test_progress},
  {"no_lost_proc", test_no_lost_proc},
  {"kill_sleeping", test_kill_sleeping},
  {"kill_running", test_kill_running},
  {"trace_events", test_trace_events},
  {"no_double_run", test_no_double_run},
};

int
main(int argc, char *argv[])
{
  char *only = argc > 1 ? argv[1] : 0;
  int run = 0, ok = 0;

  // An exact name selects one test; otherwise the argument is a prefix.
  int exact = 0;
  for (int i = 0; only && i < NELEM(tests); i++)
    if (strcmp(tests[i].name, only) == 0)
      exact = 1;

  printf("schedtest: policy=%s ncpu=%d\n", params()->policy, params()->ncpu);
  for (int i = 0; i < NELEM(tests); i++) {
    if (only && (exact ? strcmp(tests[i].name, only) != 0
                       : !startswith(tests[i].name, only)))
      continue;
    run++;
    ok += run_test(tests[i].name, tests[i].fn);
  }
  if (ok == run)
    printf("schedtest: ALL %d TESTS PASSED\n", run);
  else
    printf("schedtest: %d/%d tests passed\n", ok, run);
  exit(ok == run ? 0 : 1);
}
