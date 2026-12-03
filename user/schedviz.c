// schedviz: run a workload with the scheduler trace on, then show how it
// was scheduled: a per-cpu timeline, a per-process table and a per-cpu
// table.
//
// usage: schedviz [-s] [-d] [-t ticks] [workload [n]]
//   workload  cpu (default) | io | mixed | forkburst | prio
//   n         number of worker processes
//   -t ticks  work per process (cpu ticks, or sleep iterations for io)
//   -s        print only a one-line machine-readable summary
//   -d        print the raw events (for tools/sched-viz.py)
//
// Nothing is printed while the workload runs, so that the console does not
// perturb the schedule.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"
#include "user/schedreport.h"

#define MAXW 32

#define MAXEV 8192 // the kernel trace buffer size

static struct sched_event ev[MAXEV];
static struct sr_report rep;
static struct cpustat before[SR_MAXCPU], after[SR_MAXCPU];

static int work = 10;
static int nworkers;
static int pids[MAXW];
static char *roles[MAXW];

static int
cpu_worker(int i)
{
  spin_ticks(work);
  return 0;
}

static int
io_worker(int i)
{
  io_loop(work);
  return 0;
}

static int
mixed_worker(int i)
{
  if (i % 2 == 0)
    spin_ticks(work);
  else
    io_loop(work);
  return 0;
}

static int
burst_worker(int i)
{
  spin_ticks(work);
  return 0;
}

// Worker i asks for priority prio_min + i*step: worker 0 is the most
// important. Policies without priorities ignore the request.
static int
prio_worker(int i)
{
  struct sched_params *sp = params();
  int step = nworkers > 1 ? (sp->prio_max - sp->prio_min) / (nworkers - 1) : 0;

  setpriority(getpid(), sp->prio_min + i * step);
  spin_ticks(work);
  return 0;
}

static void
usage(void)
{
  printf("usage: schedviz [-s] [-d] [-t ticks] "
         "[cpu|io|mixed|forkburst|prio [n]]\n");
  exit(1);
}

int
main(int argc, char *argv[])
{
  int summary = 0, dump = 0, n = -1, i, tset = 0;
  char *workload = "cpu";
  int (*fn)(int) = cpu_worker;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-s") == 0) {
      summary = 1;
    } else if (strcmp(argv[i], "-d") == 0) {
      dump = 1;
    } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
      work = atoi(argv[++i]);
      tset = 1;
    } else if (argv[i][0] >= '0' && argv[i][0] <= '9') {
      n = atoi(argv[i]);
    } else if (argv[i][0] != '-') {
      workload = argv[i];
    } else {
      usage();
    }
  }

  struct sched_params *sp = params();
  int defn = sp->ncpu + 2;
  if (strcmp(workload, "cpu") == 0) {
    fn = cpu_worker;
  } else if (strcmp(workload, "io") == 0) {
    fn = io_worker;
  } else if (strcmp(workload, "mixed") == 0) {
    fn = mixed_worker;
    defn = 4;
  } else if (strcmp(workload, "forkburst") == 0) {
    fn = burst_worker;
    defn = 12;
    if (!tset)
      work = 1;
  } else if (strcmp(workload, "prio") == 0) {
    fn = prio_worker;
    defn = 3;
  } else {
    usage();
  }
  nworkers = n > 0 ? n : defn;
  if (nworkers > MAXW)
    nworkers = MAXW;
  if (work <= 0)
    work = 1;

  // Run the workload with the trace on; print nothing meanwhile.
  getschedstat(before, SR_MAXCPU);
  trace_start();
  int got = spawn(nworkers, fn, pids);
  reap(got, pids, 0);
  schedtrace_ctl(TRACE_OFF);
  int nev = schedtrace(ev, MAXEV);
  int dropped = schedtrace_ctl(TRACE_DROPPED);
  getschedstat(after, SR_MAXCPU);

  sr_analyze(&rep, ev, nev < 0 ? 0 : nev, sp->ncpu, sp->tick_interval);
  sr_set_role(&rep, getpid(), "main");
  for (i = 0; i < got; i++) {
    if (strcmp(workload, "mixed") == 0)
      roles[i] = i % 2 == 0 ? "cpu" : "io";
    else if (strcmp(workload, "prio") == 0)
      roles[i] = i == 0 ? "hi" : i == got - 1 ? "lo" : "mid";
    else if (strcmp(workload, "forkburst") == 0)
      roles[i] = "burst";
    else
      roles[i] = workload;
    sr_set_role(&rep, pids[i], roles[i]);
  }

  if (dump) {
    printf("POLICY %s %d %d\n", sp->policy, sp->ncpu, sp->tick_interval);
    for (i = 0; i < got; i++)
      printf("ROLE %d %s\n", pids[i], roles[i]);
    printf("ROLE %d main\n", getpid());
    sr_dump(&rep);
    printf("END %d\n", dropped);
    exit(0);
  }

  if (summary) {
    struct sr_summary s;
    char b1[32], b2[32], b3[32];
    uint64 spins = 0;

    // Only workers count in the summary.
    sr_set_role(&rep, getpid(), "");
    sr_summarize(&rep, &s);
    for (i = 0; i < sp->ncpu && i < SR_MAXCPU; i++)
      spins += after[i].rq_spins - before[i].rq_spins;
    printf("SUMMARY policy=%s ncpu=%d workload=%s nproc=%d span=%s util=%d "
           "jain=%d resp=%s wait=%s switches=%d migr=%d steals=%d "
           "rq_spins=%d dropped=%d\n",
           sp->policy, sp->ncpu, workload, s.nproc,
           sr_ticks(&rep, rep.t1 - rep.t0, b1), s.util, s.jain,
           sr_ticks(&rep, s.avg_resp, b2), sr_ticks(&rep, s.avg_wait, b3),
           s.switches, s.migrations, s.steals, (int)spins, dropped);
    exit(0);
  }

  printf("schedviz: policy %s, %d cpu(s), workload %s, %d processes, "
         "%d ticks each\n",
         sp->policy, sp->ncpu, workload, got, work);
  if (dropped)
    printf("warning: %d events dropped, the report is incomplete\n", dropped);
  sr_print_all(&rep, before, after);
  exit(0);
}
