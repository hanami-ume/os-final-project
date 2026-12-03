#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"
#include "user/schedreport.h"

char *sl_test = "?";
void (*sl_on_fail)(void);

int
run_test(char *name, void (*fn)(void))
{
  int pid, xstatus;

  sl_test = name;
  pid = fork();
  if (pid < 0) {
    printf("test %s: FAIL: fork failed\n", name);
    return 0;
  }
  if (pid == 0) {
    fn();
    exit(0);
  }
  if (wait(&xstatus) != pid) {
    printf("test %s: FAIL: wait failed\n", name);
    return 0;
  }
  if (xstatus != 0) {
    // CHECK already printed the reason; report crashes too.
    if (xstatus != 1)
      printf("test %s: FAIL: exit status %d\n", name, xstatus);
    return 0;
  }
  printf("test %s: OK\n", name);
  return 1;
}

int
pinfo_of(int pid, struct pinfo *out)
{
  return getpinfo(pid, out, 1) == 1 ? 0 : -1;
}

int
self_pinfo(struct pinfo *out)
{
  return pinfo_of(getpid(), out);
}

uint64
self_runticks(void)
{
  struct pinfo pi;

  if (self_pinfo(&pi) < 0)
    return 0;
  return pi.runticks;
}

static volatile uint64 sink;

void
burn(int units)
{
  for (int i = 0; i < units; i++)
    for (int j = 0; j < 1000; j++)
      sink += j ^ i;
}

void
spin_ticks(int n)
{
  uint64 target = self_runticks() + n;

  while (self_runticks() < target)
    burn(100);
}

void
spin_until(int n)
{
  int target = uptime() + n;

  while (uptime() < target)
    burn(100);
}

void
io_loop(int iters)
{
  for (int i = 0; i < iters; i++) {
    burn(10);
    pause(1);
  }
}

int
spawn(int n, int (*fn)(int), int *pids)
{
  int i;

  for (i = 0; i < n; i++) {
    int pid = fork();
    if (pid < 0)
      break;
    if (pid == 0)
      exit(fn(i));
    if (pids)
      pids[i] = pid;
  }
  return i;
}

int
reap(int n, int *pids, int *statuses)
{
  int i, k, xstatus, pid;

  for (i = 0; i < n; i++) {
    pid = wait(&xstatus);
    if (pid < 0)
      break;
    if (statuses && pids) {
      for (k = 0; k < n; k++)
        if (pids[k] == pid)
          statuses[k] = xstatus;
    }
  }
  return i;
}

struct sched_params *
params(void)
{
  static struct sched_params sp;
  static int valid;

  if (!valid) {
    if (getschedparams(&sp) < 0) {
      printf("getschedparams failed\n");
      exit(1);
    }
    valid = 1;
  }
  return &sp;
}

void
trace_start(void)
{
  schedtrace_ctl(TRACE_ON);
}

int
trace_stop(struct sched_event *buf, int max)
{
  int n;

  schedtrace_ctl(TRACE_OFF);
  n = schedtrace(buf, max);
  if (schedtrace_ctl(TRACE_DROPPED) != 0)
    return -1;
  trace_report_on_fail(buf, n);
  return n;
}

static struct sched_event *fail_ev;
static int fail_n;

static void
print_fail_report(void)
{
  static struct sr_report r;
  struct sched_params *sp = params();

  printf("--- schedule of the failed test ---\n");
  sr_analyze(&r, fail_ev, fail_n, sp->ncpu, sp->tick_interval);
  sr_print_timeline(&r, 60);
  sr_print_procs(&r, 0);
  printf("--- end of schedule ---\n");
}

void
trace_report_on_fail(struct sched_event *ev, int n)
{
  fail_ev = ev;
  fail_n = n;
  sl_on_fail = print_fail_report;
}

#define MAXPID 4096

int
trace_check_runs(struct sched_event *ev, int n)
{
  // running_on[pid] = cpu + 1 while the pid is in a run interval.
  static uchar running_on[MAXPID];
  static int cpu_runs[64]; // pid currently running on each cpu
  static uchar seen[MAXPID];

  memset(running_on, 0, sizeof(running_on));
  memset(cpu_runs, 0, sizeof(cpu_runs));
  memset(seen, 0, sizeof(seen));

  for (int i = 0; i < n; i++) {
    struct sched_event *e = &ev[i];
    int pid = e->pid;
    if (pid <= 0 || pid >= MAXPID || e->cpu >= 64)
      continue;
    // Only run/stop events matter here; other events (DEMOTE, PRIO, ...)
    // can come before the first stop of a process that was running when
    // tracing started.
    if (e->type != EV_RUN && !EV_IS_STOP(e->type))
      continue;
    int first = !seen[pid];
    seen[pid] = 1;

    if (e->type == EV_RUN) {
      if (running_on[pid]) {
        printf("trace: pid %d runs on cpu %d while running on cpu %d "
               "(event %d)\n",
               pid, e->cpu, running_on[pid] - 1, i);
        return -1;
      }
      if (cpu_runs[e->cpu] != 0 && cpu_runs[e->cpu] != pid) {
        printf("trace: cpu %d runs pid %d while running pid %d (event %d)\n",
               e->cpu, pid, cpu_runs[e->cpu], i);
        return -1;
      }
      running_on[pid] = e->cpu + 1;
      cpu_runs[e->cpu] = pid;
    } else if (EV_IS_STOP(e->type)) {
      if (!running_on[pid]) {
        // The pid may have been running when tracing started.
        if (first)
          continue;
        printf("trace: pid %d stops (type %d) without running (event %d)\n",
               pid, e->type, i);
        return -1;
      }
      if (running_on[pid] - 1 != e->cpu) {
        printf("trace: pid %d stops on cpu %d but runs on cpu %d (event %d)\n",
               pid, e->cpu, running_on[pid] - 1, i);
        return -1;
      }
      running_on[pid] = 0;
      cpu_runs[e->cpu] = 0;
    }
  }
  return 0;
}

int
jain_index(uint64 *x, int n)
{
  uint64 sum = 0, sumsq = 0;

  for (int i = 0; i < n; i++) {
    sum += x[i];
    sumsq += x[i] * x[i];
  }
  if (sumsq == 0)
    return 1000;
  return (int)((sum * sum * 1000) / (n * sumsq));
}

int
startswith(const char *s, const char *prefix)
{
  while (*prefix)
    if (*s++ != *prefix++)
      return 0;
  return 1;
}
