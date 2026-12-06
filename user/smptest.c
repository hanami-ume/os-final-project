// smptest: L3 tests for multi-core scheduling (run with CPUS >= 2). See
// doc/testing.md. Tests that check a property of per-cpu run queues
// (placement, stealing, wakeup affinity, per-cpu preemption) apply only
// when getschedparams() says the policy has them; balance, boost and
// stress tests apply to any policy.
//
//   smptest           run all tests that apply to the current parameters
//   smptest <name>    run test <name>
//
// Most checks are made on the scheduler trace: the tests replay it and
// keep, for each process, its state (waiting, running, sleeping), its
// MLFQ level (from EV_NEW/EV_DEMOTE/EV_BOOST) and the cpu queue it waits
// in when that can be known.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"
#include "user/schedreport.h"

#define MAXEV 8192
static struct sched_event ev[MAXEV];
static struct sr_report rep;

#define MAXW 32

static int deadline;

static void
need_smp(void)
{
  CHECK(params()->ncpu >= 2, "smptest needs CPUS >= 2 (ncpu=%d)",
        params()->ncpu);
}

static int
ncpu(void)
{
  int n = params()->ncpu;
  return n > SR_MAXCPU ? SR_MAXCPU : n;
}

static uint64
tick_time(void)
{
  return params()->tick_interval;
}

// Ticks with one decimal, for messages.
static char *
fmt_ticks(uint64 t, char *buf)
{
  return sr_ticks(&rep, t, buf);
}

static int
stop_trace(void)
{
  int nev = trace_stop(ev, MAXEV);
  CHECK(nev > 0, "trace empty or dropped events (n=%d)", nev);
  CHECK(trace_check_runs(ev, nev) == 0, "run intervals inconsistent");
  sr_analyze(&rep, ev, nev, params()->ncpu, params()->tick_interval);
  return nev;
}

static int
index_of(int pid, int *pids, int n)
{
  for (int i = 0; i < n; i++)
    if (pids[i] == pid)
      return i;
  return -1;
}

// burn() units that take about `cycles` timer cycles. Measured over 3
// ticks, in chunks, so the cost of uptime() is small.
static int
burn_units(uint64 cycles)
{
  int t0 = uptime(), units = 0;
  while (uptime() == t0)
    ;
  t0 = uptime();
  while (uptime() < t0 + 3) {
    burn(50);
    units += 50;
  }
  int n = (int)((uint64)units * cycles / (3 * tick_time()));
  return n < 1 ? 1 : n;
}

static int
hog_child(int i)
{
  while (uptime() < deadline)
    burn(50);
  return 0;
}

//
// Trace replay.
//

#define MAXPID 4096
enum { S_NONE, S_WAIT, S_RUN, S_SLEEP, S_DEAD };

struct pstate {
  int st;
  int level;    // -1 if unknown
  int home;     // cpu queue it waits in, -1 if unknown
  int cpu;      // cpu it runs on / last ran on, -1 if unknown
  int woke;     // waiting because it woke up
  int demoted;  // demoted during the current run
  int stolen;   // its next run was obtained by stealing
  uint64 since; // time of the last state change
};
static struct pstate ps[MAXPID];

static struct pstate *
P(int pid)
{
  return &ps[pid % MAXPID];
}

// Set up the replay: processes whose first event ends a run were running
// when the trace started. Returns how many.
static int
replay_init(int nev)
{
  static char seen[MAXPID];
  int nrun = 0;

  memset(ps, 0, sizeof(ps));
  memset(seen, 0, sizeof(seen));
  for (int i = 0; i < MAXPID; i++) {
    ps[i].level = ps[i].home = ps[i].cpu = -1;
  }
  for (int i = 0; i < nev; i++) {
    int pid = ev[i].pid;
    if (pid == 0 || seen[pid % MAXPID])
      continue;
    seen[pid % MAXPID] = 1;
    if (EV_IS_STOP(ev[i].type)) {
      P(pid)->st = S_RUN;
      P(pid)->cpu = ev[i].cpu;
      nrun++;
    }
  }
  return nrun;
}

// Apply event e to the replay state. Updates *nwait/*nrun if not 0.
static void
replay(struct sched_event *e, int *nwait, int *nrun)
{
  struct pstate *s = P(e->pid);
  int was = s->st;

  switch (e->type) {
  case EV_NEW:
    s->level = 0;
    s->home = -1;
    // fall through
  case EV_WAKE:
    s->st = S_WAIT;
    s->woke = e->type == EV_WAKE;
    if (e->type == EV_WAKE)
      s->home = params()->wake_affine ? s->cpu : -1;
    break;
  case EV_PREEMPT:
  case EV_YIELD:
    s->st = S_WAIT;
    s->woke = 0;
    s->home = e->cpu; // stays on its cpu
    break;
  case EV_STEAL:
    s->stolen = 1;
    return;
  case EV_RUN:
    s->stolen = 0;
    s->st = S_RUN;
    s->cpu = e->cpu;
    s->home = -1;
    s->demoted = 0;
    break;
  case EV_SLEEP:
    s->st = S_SLEEP;
    break;
  case EV_EXIT:
    s->st = S_DEAD;
    break;
  case EV_DEMOTE:
    s->level = e->arg;
    s->demoted = 1;
    return;
  case EV_BOOST:
    for (int i = 0; i < MAXPID; i++)
      if (ps[i].level > 0)
        ps[i].level = 0;
    return;
  default:
    return;
  }
  if (was != s->st)
    s->since = e->time;
  if (nwait) {
    *nwait += (s->st == S_WAIT) - (was == S_WAIT);
    *nrun += (s->st == S_RUN) - (was == S_RUN);
  }
}

// Work conservation. For each wait of the processes in pids (from
// becoming RUNNABLE to running), the part of it during which some cpu was
// idle. Returns the longest; *total gets the sum over all waits and *pid
// the process of the longest.
static uint64
idle_while_waiting(int nev, int *pids, int n, uint64 *total, int *pid)
{
  int nwait = 0, nrun = replay_init(nev);
  uint64 acc[MAXW], longest = 0, prev = nev ? ev[0].time : 0;

  memset(acc, 0, sizeof(acc));
  *total = 0;
  *pid = -1;
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    // Charge [prev, now) to every waiting process if a cpu was idle.
    if (nrun < params()->ncpu)
      for (int k = 0; k < n; k++)
        if (P(pids[k])->st == S_WAIT)
          acc[k] += e->time - prev;
    prev = e->time;
    int k = index_of(e->pid, pids, n);
    if (k >= 0 && e->type == EV_RUN) {
      *total += acc[k];
      if (acc[k] > longest) {
        longest = acc[k];
        *pid = e->pid;
      }
      acc[k] = 0;
    }
    replay(e, &nwait, &nrun);
  }
  return longest;
}

// Check every steal in ev[0..nev) whose stolen process has a known queue
// and level: no other process of pids known to wait in the victim's queue
// had a higher level. A process that became RUNNABLE less than 50 us
// before the steal is not counted: EV_NEW/EV_WAKE/EV_PREEMPT are traced
// just before the process is queued, and EV_STEAL just after the thief
// took its process, so the trace can show it waiting there already when
// the thief chose (the waker spinning on the victim's lock meanwhile). Returns the number of violations; *checked and
// *mixed (the victim also had processes at other levels) are counted.
static int
check_steal_order(int nev, int *pids, int n, int *checked, int *mixed)
{
  int nw = 0, nr = 0, bad = 0;

  *checked = *mixed = 0;
  replay_init(nev);
  for (int i = 0; i < nev; i++) {
    if (ev[i].type == EV_STEAL) {
      struct pstate *s = P(ev[i].pid);
      int v = ev[i].arg;
      if (s->level >= 0 && s->home == v) {
        int other = 0;
        (*checked)++;
        for (int k = 0; k < n; k++) {
          struct pstate *o = P(pids[k]);
          if (pids[k] == ev[i].pid || o->st != S_WAIT || o->home != v ||
              o->level < 0 || ev[i].time - o->since < tick_time() / 2000)
            continue;
          if (o->level != s->level)
            other = 1;
          if (o->level < s->level) {
            if (bad == 0)
              printf("steal of pid %d (level %d) from cpu %d, while pid %d "
                     "waited there at level %d\n",
                     ev[i].pid, s->level, v, pids[k], o->level);
            bad++;
            break;
          }
        }
        *mixed += other;
      }
    }
    replay(&ev[i], &nw, &nr);
  }
  return bad;
}

//
// smp_balance: cpu-bound processes are spread over all cpus.
//

static int
spin_child(int i)
{
  spin_ticks(deadline); // deadline holds the work here
  return 0;
}

static void
test_smp_balance(void)
{
  need_smp();
  int n = 2 * ncpu(), work = 8, pids[MAXW];
  char b1[16], b2[16];

  deadline = work;
  trace_start();
  CHECK(spawn(n, spin_child, pids) == n, "spawn");
  CHECK(reap(n, pids, 0) == n, "reap");
  int nev = stop_trace();

  // Span from the first fork to the last exit.
  uint64 t0 = 0, t1 = 0;
  int first = 1;
  for (int i = 0; i < nev; i++) {
    if (index_of(ev[i].pid, pids, n) < 0)
      continue;
    if (ev[i].type == EV_NEW && first) {
      t0 = ev[i].time;
      first = 0;
    }
    if (ev[i].type == EV_EXIT)
      t1 = ev[i].time;
  }
  uint64 span = t1 - t0;
  uint64 ideal = (uint64)n * work / ncpu() * tick_time();
  printf("smp_balance: %d x %d ticks on %d cpus: span %s ticks (ideal %s)\n", n,
         work, ncpu(), fmt_ticks(span, b1), fmt_ticks(ideal, b2));
  CHECK(span <= ideal * 13 / 10 + 3 * tick_time(),
        "%d processes of %d ticks on %d cpus took %s ticks (ideal %s)", n, work,
        ncpu(), fmt_ticks(span, b1), fmt_ticks(ideal, b2));

  // Every cpu was kept busy.
  for (int c = 0; c < ncpu(); c++) {
    uint64 busy = 0;
    for (int k = 0; k < n; k++) {
      struct sr_proc *p = sr_find(&rep, pids[k]);
      if (p)
        busy += p->percpu[c];
    }
    CHECK(busy * 10 >= span * 7, "cpu %d ran the workers only %s of %s ticks",
          c, fmt_ticks(busy, b1), fmt_ticks(span, b2));
  }

  // Per-cpu queues: fork itself places new processes on other cpus (not
  // only stealing does): count the children whose first run, not obtained
  // by stealing, was on another cpu than the one that forked them.
  if (params()->percpu) {
    static int newcpu[MAXPID], stolen[MAXPID], ran[MAXPID];
    int elsewhere = 0, steals = 0;
    memset(ran, 0, sizeof(ran));
    memset(stolen, 0, sizeof(stolen));
    for (int i = 0; i < nev; i++) {
      int pid = ev[i].pid, x = pid % MAXPID;
      if (index_of(pid, pids, n) < 0)
        continue;
      if (ev[i].type == EV_NEW)
        newcpu[x] = ev[i].cpu;
      if (ev[i].type == EV_STEAL && !ran[x])
        stolen[x] = 1;
      if (ev[i].type == EV_RUN && !ran[x]) {
        ran[x] = 1;
        steals += stolen[x];
        if (!stolen[x] && ev[i].cpu != newcpu[x])
          elsewhere++;
      }
    }
    printf("smp_balance: %d of %d new processes first ran on another cpu than "
           "their parent's without being stolen (%d stolen)\n",
           elsewhere, n, steals);
    CHECK(elsewhere >= ncpu() - 1,
          "only %d new processes were placed on another cpu than their "
          "parent's (%d were stolen): fork does not spread them",
          elsewhere, steals);
  }
}

//
// smp_steal: an idle cpu takes work from busy cpus.
//

static int
steal_child(int i)
{
  if (i < 0) // io-bound
    io_loop(-i);
  else
    spin_ticks(i);
  return 0;
}

static int steal_work[MAXW];

static int
steal_worker(int i)
{
  return steal_child(steal_work[i]);
}

static void
test_smp_steal(void)
{
  need_smp();
  struct sched_params *sp = params();
  int nh = 2 * ncpu() + 1, nio = 2 * ncpu(), n = nh + nio, pids[MAXW];
  char b1[16], b2[16];

  // Cpu-bound processes of different lengths: whatever the placement, some
  // cpus run out of work long before the others.
  for (int i = 0; i < nh; i++)
    steal_work[i] = 2 + 3 * i;
  for (int i = 0; i < nio; i++)
    steal_work[nh + i] = -30;

  trace_start();
  CHECK(spawn(n, steal_worker, pids) == n, "spawn");
  CHECK(reap(n, pids, 0) == n, "reap");
  int nev = stop_trace();

  int steals = 0;
  for (int i = 0; i < nev; i++)
    if (ev[i].type == EV_STEAL)
      steals++;
  // No cpu stays idle while a process waits, for longer than an idle cpu
  // needs to notice (its next timer tick).
  uint64 total;
  int who;
  uint64 longest = idle_while_waiting(nev, pids, n, &total, &who);
  printf("smp_steal: %d steals; waiting while a cpu was idle: longest %s, "
         "total %s ticks\n",
         steals, fmt_ticks(longest, b1), fmt_ticks(total, b2));
  CHECK(longest <= 2 * tick_time(),
        "pid %d waited %s ticks while a cpu was idle (%s ticks in all)", who,
        fmt_ticks(longest, b1), fmt_ticks(total, b2));
  CHECK(steals > 0, "no process was stolen");

  // A thief takes a process from the highest non-empty level of the
  // victim (see smp_steal_prio for a workload made to test this, and for
  // why one violation is tolerated).
  if (sp->nlevels > 1) {
    int checked, mixed;
    int bad = check_steal_order(nev, pids, n, &checked, &mixed);
    CHECK(bad <= 1, "%d of %d steals did not take the highest-level process",
          bad, checked);
  }
}

//
// smp_steal_prio: a thief takes a high-level process. "lo" processes sink
// to the bottom level and then block; "hi" processes (two thirds, so that
// some are still queued after the first steals) block at once (level 0). The ones that last ran on one cpu are killed, and the others are
// released together: they go back to their cpus (wakeup affinity), so
// every other cpu's queue holds both kinds while the emptied cpu steals.
//

static int sp_gate[2], sp_ready[2];

static int
sp_child(int i)
{
  struct sched_params *sp = params();
  int lo = i % 3 == 2, chain = 0;
  char c;

  for (int k = 0; k + 1 < sp->nlevels; k++)
    chain += sp->level_slice[k];
  close(sp_gate[1]);
  close(sp_ready[0]);
  if (lo)
    spin_ticks(chain + 1);
  close(sp_ready[1]);
  read(sp_gate[0], &c, 1); // EOF when the parent closes the gate
  spin_ticks(lo ? 3 * sp->level_slice[sp->nlevels - 1] : 2);
  return 0;
}

static void
test_smp_steal_prio(void)
{
  need_smp();
  int n = 6 * ncpu(), pids[MAXW], checked = 0, mixed = 0, bad = 0;
  if (n > MAXW)
    n = MAXW;
  char c;

  // The scenario depends on timing (a boost in the middle of a round puts
  // everybody back at level 0, a thief can take the only queued process
  // before the next one is woken): repeat until it happened a few times.
  int round;
  for (round = 0; round < 8 && (round < 3 || mixed < 6); round++) {
    CHECK(pipe(sp_gate) == 0 && pipe(sp_ready) == 0, "pipe");
    trace_start();
    CHECK(spawn(n, sp_child, pids) == n, "spawn");
    close(sp_ready[1]);
    CHECK(read(sp_ready[0], &c, 1) == 0, "ready");
    close(sp_ready[0]);
    // Empty the cpu the first child last ran on.
    struct pinfo pi;
    CHECK(pinfo_of(pids[0], &pi) == 0, "getpinfo");
    int empty = pi.last_cpu, killed = 0;
    for (int k = 0; k < n; k++) {
      CHECK(pinfo_of(pids[k], &pi) == 0, "getpinfo");
      if (pi.last_cpu == empty) {
        CHECK(kill(pids[k]) == 0, "kill");
        killed++;
      }
    }
    for (int k = 0; k < killed; k++)
      CHECK(wait(0) > 0, "wait");
    close(sp_gate[0]);
    close(sp_gate[1]); // everybody else wakes up
    CHECK(reap(n - killed, 0, 0) == n - killed, "reap");
    int nev = stop_trace();
    int ck, mx;
    bad += check_steal_order(nev, pids, n, &ck, &mx);
    checked += ck;
    mixed += mx;
  }
  printf("smp_steal_prio: %d rounds, %d steals checked, %d with other levels "
         "waiting on the victim, %d took a lower level\n",
         round, checked, mixed, bad);
  CHECK(mixed >= 1,
        "no steal found processes of other levels waiting on the victim: "
        "the scenario did not happen");
  // The trace cannot show exactly when a process entered a queue (see
  // check_steal_order): if the vcpu holding the victim's lock is held up
  // by the host for longer than the margin, a process still spinning on
  // that lock looks queued. A thief that takes a lower level does so in
  // (nearly) every mixed steal; a correct one only in such rare races.
  CHECK(bad * 4 <= mixed,
        "%d of %d steals did not take the highest-level process (%d of them "
        "with other levels waiting)",
        bad, checked, mixed);
}

//
// Wakeup affinity and per-cpu preemption: one cpu-bound process per cpu,
// plus I/O-bound processes that sleep and wake up again and again.
//

// I/O-bound processes wait for a byte on their own pipe; the test process
// writes to one of them at a time, so where each woken process goes is
// decided by the policy alone (not by the order in which a batch of
// sleepers is woken up, and not always from the same cpu).
#define AFF_ROUNDS 15
static int aff_pipe[MAXW][2];

static int
aff_io(int k)
{
  char c;

  for (int i = 0; i < ncpu(); i++) {
    close(aff_pipe[i][1]);
    if (i != k)
      close(aff_pipe[i][0]);
  }
  while (read(aff_pipe[k][0], &c, 1) == 1)
    burn(10);
  return 0;
}

struct affres {
  int wakeruns, same;      // runs after a wakeup; on the cpu it ran on before
  uint64 lat_sum, lat_max; // wakeup -> run
  int hog_preempts, spurious;
  int eligible, late; // woken while a lower-level hog ran on its cpu
  uint64 late_max;
  int io_runs, io_migr;
  int moved; // woken, then ran on another cpu without being stolen
  int moved_pid, moved_from, moved_to;
};

static void
aff_run(struct affres *r, int *pids)
{
  int nh = ncpu(), n = 2 * ncpu();

  memset(r, 0, sizeof(*r));
  deadline = uptime() + 1000; // the hogs are killed when the io ones finish
  CHECK(spawn(nh, hog_child, pids) == nh, "spawn");
  // Let the hogs sink to the bottom level first.
  pause(5);
  for (int k = 0; k < nh; k++)
    CHECK(pipe(aff_pipe[k]) == 0, "pipe");
  // The hogs' levels: at the bottom they emit no more EV_DEMOTE.
  int hoglevel[MAXW];
  for (int k = 0; k < nh; k++) {
    struct pinfo pi;
    hoglevel[k] = pinfo_of(pids[k], &pi) == 0 ? pi.level : -1;
  }
  trace_start();
  for (int k = 0; k < nh; k++) {
    int pid = fork();
    CHECK(pid >= 0, "fork");
    if (pid == 0)
      exit(aff_io(k));
    pids[nh + k] = pid;
  }
  for (int k = 0; k < nh; k++)
    close(aff_pipe[k][0]);
  for (int i = 0; i < AFF_ROUNDS; i++) {
    for (int k = 0; k < nh; k++) {
      CHECK(write(aff_pipe[k][1], "x", 1) == 1, "write");
      pause(1);
    }
  }
  for (int k = 0; k < nh; k++)
    close(aff_pipe[k][1]);
  for (int i = nh; i < n; i++) {
    int st;
    int pid = wait(&st);
    CHECK(index_of(pid, pids + nh, nh) >= 0, "a hog exited early");
  }
  for (int i = 0; i < nh; i++)
    kill(pids[i]);
  CHECK(reap(nh, pids, 0) == nh, "reap");
  int nev = stop_trace();

  // For each wakeup of an io process: what ran on each cpu at that moment
  // (the cpu it will run on is known only then, unless wake_affine).
  static int running[SR_MAXCPU], atwake[MAXW][SR_MAXCPU];
  memset(running, 0, sizeof(running));
  replay_init(nev);
  for (int k = 0; k < nh; k++) {
    struct pstate *h = P(pids[k]);
    h->level = hoglevel[k];
    if (h->st == S_RUN && h->cpu >= 0 && h->cpu < SR_MAXCPU)
      running[h->cpu] = pids[k]; // running when the trace started
  }
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    int k = index_of(e->pid, pids, n);
    struct pstate *s = P(e->pid);
    if (k >= nh && e->type == EV_WAKE)
      memmove(atwake[k], running, sizeof(running));
    if (k >= nh && e->type == EV_RUN && s->st == S_WAIT && s->woke &&
        !s->stolen && e->cpu < SR_MAXCPU) {
      // The cpu it ran on was running a hog of a lower level when it
      // woke up: it must preempt that hog by the cpu's next tick.
      int h = atwake[k][e->cpu], hk = index_of(h, pids, nh);
      if (hk >= 0 && s->level >= 0 && P(h)->level > s->level) {
        uint64 lat = e->time - s->since;
        r->eligible++;
        if (lat * 4 > tick_time() * 5) {
          r->late++;
          if (lat > r->late_max)
            r->late_max = lat;
        }
      }
    }
    if (e->cpu < SR_MAXCPU) {
      if (e->type == EV_RUN)
        running[e->cpu] = e->pid;
      else if (EV_IS_STOP(e->type) && running[e->cpu] == e->pid)
        running[e->cpu] = 0;
    }
    if (k >= nh && e->type == EV_RUN && s->st == S_WAIT && s->woke) {
      r->wakeruns++;
      if (e->cpu == s->cpu)
        r->same++;
      else if (!s->stolen && r->moved++ == 0) {
        r->moved_pid = e->pid;
        r->moved_from = s->cpu;
        r->moved_to = e->cpu;
      }
      uint64 lat = e->time - s->since;
      r->lat_sum += lat;
      if (lat > r->lat_max)
        r->lat_max = lat;
    }
    if (k >= nh && e->type == EV_RUN) {
      r->io_runs++;
      if (s->cpu >= 0 && s->cpu != e->cpu)
        r->io_migr++;
    }
    // A hog preempted although nothing it should give way to was waiting
    // on its cpu: the next process to run there is itself again.
    if (k >= 0 && k < nh && e->type == EV_PREEMPT && !s->demoted) {
      r->hog_preempts++;
      for (int j = i + 1; j < nev; j++) {
        if (ev[j].type == EV_RUN && ev[j].cpu == e->cpu) {
          if (ev[j].pid == e->pid)
            r->spurious++;
          break;
        }
      }
    }
    replay(e, 0, 0);
  }
}

static void
test_smp_affinity(void)
{
  need_smp();
  int pids[MAXW];
  struct affres r;

  aff_run(&r, pids);
  printf("smp_affinity: %d of %d wakeups ran on the same cpu; %d migrations "
         "in %d runs\n",
         r.same, r.wakeruns, r.io_migr, r.io_runs);
  CHECK(r.wakeruns >= 20, "only %d wakeups observed", r.wakeruns);
  // A woken process is put in the queue of the cpu it last ran on; only a
  // steal (EV_STEAL) can make it run elsewhere.
  CHECK(r.moved == 0,
        "%d woken processes ran on another cpu without being stolen (first: "
        "pid %d, last ran on cpu %d, woke up and ran on cpu %d)",
        r.moved, r.moved_pid, r.moved_from, r.moved_to);
  CHECK(r.same * 10 >= r.wakeruns * 7,
        "only %d of %d woken processes ran on the cpu they ran on before",
        r.same, r.wakeruns);
  CHECK(r.io_migr * 10 <= r.io_runs * 3,
        "I/O-bound processes migrated %d times in %d runs", r.io_migr,
        r.io_runs);
}

static void
test_smp_local_preempt(void)
{
  need_smp();
  int pids[MAXW];
  struct affres r;
  char b1[16], b2[16];

  aff_run(&r, pids);
  CHECK(r.wakeruns >= 20, "only %d wakeups observed", r.wakeruns);
  uint64 avg = r.lat_sum / r.wakeruns;
  printf("smp_local_preempt: wakeup latency avg %s max %s ticks; %d woken "
         "while a lower-level hog ran on their cpu, %d of them waited more "
         "than 1.25 ticks; %d hog preemptions, %d for nothing\n",
         fmt_ticks(avg, b1), fmt_ticks(r.lat_max, b2), r.eligible, r.late,
         r.hog_preempts, r.spurious);
  // A woken process at a higher level than the hog running on its cpu
  // preempts it at that cpu's next tick (at most a tick away; 1.25 allows
  // for timer jitter), whatever the hog's remaining slice.
  CHECK(r.eligible >= 10, "only %d wakeups found a lower-level hog running",
        r.eligible);
  CHECK(r.late * 10 <= r.eligible,
        "%d of %d processes woken while a lower-level hog ran on their cpu "
        "waited more than 1.25 ticks (longest %s): no preemption",
        r.late, r.eligible, fmt_ticks(r.late_max, b1));
  // ... and only that cpu's process: the hogs of other cpus are not
  // preempted for it. (A hog that gives up the cpu at the end of its
  // bottom-level allotment while nothing else waits there looks the same.)
  CHECK(r.spurious * 20 <= r.wakeruns,
        "%d of %d preemptions of cpu-bound processes were for nothing (the "
        "same process ran again on that cpu: preempted for a process queued "
        "on another cpu, or a yield at the end of a bottom-level allotment "
        "with nobody waiting); %d wakeups",
        r.spurious, r.hog_preempts, r.wakeruns);
}

//
// smp_boost: the periodic boost moves every process, on every cpu, back
// to level 0.
//

static void
test_smp_boost(void)
{
  need_smp();
  struct sched_params *sp = params();
  int n = 2 * ncpu(), pids[MAXW];
  int chain = 0;

  for (int k = 0; k + 1 < sp->nlevels; k++)
    chain += sp->level_slice[k];
  int t0 = uptime();
  int nb = (t0 + 4) / sp->boost_interval * sp->boost_interval;
  while (nb <= t0 + 4)
    nb += sp->boost_interval;
  deadline = nb + 2 * chain * (n / ncpu()) + 10;

  trace_start();
  CHECK(spawn(n, hog_child, pids) == n, "spawn");
  CHECK(reap(n, pids, 0) == n, "reap");
  int nev = stop_trace();

  // Find the first boost after which every hog had already been demoted.
  replay_init(nev);
  int b = -1;
  for (int i = 0; i < nev && b < 0; i++) {
    if (ev[i].type == EV_BOOST) {
      int all = 1;
      for (int k = 0; k < n; k++)
        if (P(pids[k])->level < 1)
          all = 0;
      if (all)
        b = i;
    }
    replay(&ev[i], 0, 0);
  }
  CHECK(b >= 0, "no boost found after all processes were demoted");

  // After it, each hog's first demotion is from level 0 to level 1.
  int cpus_seen = 0;
  for (int k = 0; k < n; k++) {
    int first = -1, cpu = -1;
    for (int i = b + 1; i < nev; i++) {
      if (ev[i].pid != pids[k])
        continue;
      // A cpu that ticked at the same moment may not have seen the boost
      // yet: ignore its demotions within the boost's tick.
      if (ev[i].type == EV_DEMOTE && ev[i].tick == ev[b].tick && ev[i].arg != 1)
        continue;
      if (ev[i].type == EV_DEMOTE) {
        first = ev[i].arg;
        cpu = ev[i].cpu;
        break;
      }
      if (ev[i].type == EV_BOOST)
        break;
    }
    CHECK(first == 1,
          "after the boost, pid %d (on cpu %d) was demoted to level %d first "
          "(expected 1: it should have been back at level 0)",
          pids[k], cpu, first);
    if (cpu >= 0)
      cpus_seen |= 1 << cpu;
  }
  int ncs = 0;
  for (int c = 0; c < ncpu(); c++)
    ncs += (cpus_seen >> c) & 1;
  CHECK(ncs >= 2, "the boosted processes ran on only %d cpu(s)", ncs);
}

//
// smp_forkwait: fork a child that exits at once, and wait for it, many
// times. The child is often put on an idle cpu, asleep in wfi until its
// next timer tick (xv6 has no IPIs); a cpu that runs out of work must take
// it instead of leaving it there, or every round costs up to a tick.
//
// Then the same after keeping the parent's cpu busy for longer than an
// idle cpu polls (idle_poll), so the child's cpu is surely asleep: when
// the parent waits, its own cpu must steal the child, even though it is
// the only process queued there. (Back to back, a polling cpu would run
// the child itself and hide this.)
//

static void
test_smp_forkwait(void)
{
  need_smp();
  int rounds = 100;
  int t0 = uptime();

  for (int i = 0; i < rounds; i++) {
    int pid = fork();
    CHECK(pid >= 0, "fork");
    if (pid == 0)
      exit(i % 100);
    int st;
    CHECK(wait(&st) == pid && st == i % 100, "wait");
  }
  int t = uptime() - t0;
  printf("smp_forkwait: %d fork/exit/wait rounds in %d ticks\n", rounds, t);
  CHECK(t <= rounds / 5, "%d rounds of fork/exit/wait took %d ticks", rounds,
        t);

  uint64 busy = 2 * (uint64)params()->idle_poll;
  if (busy < tick_time() / 5)
    busy = tick_time() / 5;
  int spin = burn_units(busy), n = 20, pids[20];
  trace_start();
  for (int i = 0; i < n; i++) {
    burn(spin);
    pids[i] = fork();
    CHECK(pids[i] >= 0, "fork");
    if (pids[i] == 0)
      exit(0);
    CHECK(wait(0) == pids[i], "wait");
  }
  int nev = stop_trace();
  uint64 newt[20], sum = 0, max = 0;
  int seen = 0;
  memset(newt, 0, sizeof(newt));
  for (int i = 0; i < nev; i++) {
    int k = index_of(ev[i].pid, pids, n);
    if (k < 0)
      continue;
    if (ev[i].type == EV_NEW)
      newt[k] = ev[i].time;
    else if (ev[i].type == EV_RUN && newt[k]) {
      uint64 d = ev[i].time - newt[k];
      sum += d;
      max = d > max ? d : max;
      newt[k] = 0;
      seen++;
    }
  }
  CHECK(seen == n, "saw %d of %d children start", seen, n);
  char b1[16], b2[16], b3[16];
  printf("smp_forkwait: after the parent's cpu was busy %s ticks, children "
         "started after avg %s, max %s ticks\n",
         fmt_ticks(busy, b1), fmt_ticks(sum / n, b2), fmt_ticks(max, b3));
  CHECK(sum / n * 10 <= tick_time(),
        "children forked after a long idle waited %s ticks on average to "
        "start: left on a sleeping cpu instead of being stolen",
        fmt_ticks(sum / n, b2));
}

//
// smp_idle_poll: a cpu that went idle a moment ago picks up new work at
// once. Without IPIs it would sleep in wfi until its next tick, and work
// put in its queue would wait until some busy cpu ran out of work and
// stole it. (usertests' reparent2 ran out of processes that way: init,
// reaping orphans, waited each time behind busy cpus while one slept.)
//
// A child blocks on a pipe. Each round the parent wakes it with a byte
// (it goes back to its last cpu, which is idle), keeps its own cpu busy
// for T, less than half the polling window, then reads the child's reply.
// The child must run long before T is over; without polling it runs only
// when the parent blocks on the reply and its cpu steals the child. The
// child's cpu is idle for less than T between rounds, so it keeps polling.
//
// A round is judged only if the child last ran on another cpu than the
// parent. If a hiccup of the host (a QEMU vcpu thread descheduled) lets the
// parent's cpu take the child, wakeup affinity sends it back to the busy
// parent's cpu, while the other cpus, idle for longer than the polling
// window, sleep until their next tick; that lasts up to a tick, so rounds
// go on until enough were judged.
//

static void
test_smp_idle_poll(void)
{
  need_smp();
  uint64 T = params()->idle_poll / 2;
  if (T > tick_time() / 20)
    T = tick_time() / 20;
  CHECK(T > 0, "idle_poll is 0");

  int spin = burn_units(T);

  int down[2], up[2];
  char b = 1;
  CHECK(pipe(down) == 0 && pipe(up) == 0, "pipe");
  int child = fork();
  CHECK(child >= 0, "fork");
  if (child == 0) {
    while (read(down[0], &b, 1) == 1 && b != 0)
      write(up[1], &b, 1);
    exit(0);
  }

  // Polling covers cpus that went idle less than idle_poll ago (as in a
  // fork storm, where they keep getting work). So start with every cpu
  // busy: hogs on the others, the parent on its own, until the same tick.
  // The hogs then exit and their cpus start polling as the rounds begin.
  int nh = ncpu() - 1, hogs[MAXW];
  deadline = uptime() + 2;
  CHECK(spawn(nh, hog_child, hogs) == nh, "spawn");
  while (uptime() < deadline)
    burn(10);

  enum { WANT = 28, SKIP = 2, MAXR = 100 };
  static char judge[MAXR];
  int rounds = 0, judged = 0;
  trace_start();
  for (; rounds < MAXR && judged < WANT; rounds++) {
    struct pinfo me, ch;
    CHECK(pinfo_of(getpid(), &me) == 0 && pinfo_of(child, &ch) == 0,
          "getpinfo");
    judge[rounds] = rounds >= SKIP && ch.last_cpu != me.last_cpu;
    judged += judge[rounds];
    CHECK(write(down[1], &b, 1) == 1, "write");
    burn(spin);
    CHECK(read(up[0], &b, 1) == 1, "read");
  }
  int nev = stop_trace();
  b = 0;
  write(down[1], &b, 1);
  for (int i = 0; i <= nh; i++) {
    int w = wait(0);
    CHECK(w == child || index_of(w, hogs, nh) >= 0, "wait returned %d", w);
  }

  // Child: EV_WAKE -> EV_RUN of the judged rounds (not the first ones:
  // the hogs may still be running then). Times are in timer cycles: 10 per
  // microsecond on QEMU virt.
  uint64 woke = 0, sum = 0, max = 0;
  int n = 0, k = 0;
  for (int i = 0; i < nev; i++) {
    if (ev[i].pid != child)
      continue;
    if (ev[i].type == EV_WAKE)
      woke = ev[i].time;
    else if (ev[i].type == EV_RUN && woke) {
      if (k < rounds && judge[k]) {
        uint64 d = ev[i].time - woke;
        sum += d;
        if (d > max)
          max = d;
        n++;
      }
      k++;
      woke = 0;
    }
  }
  CHECK(k >= rounds - 1 && n > 0, "saw %d wakeups in %d rounds", k, rounds);
  CHECK(judged >= WANT,
        "in only %d of %d rounds was the child woken onto another cpu than "
        "the waker's: it keeps ending up on the waker's cpu (idle cpus do not "
        "take it while the waker is busy)",
        judged, rounds);
  uint64 avg = sum / n;
  printf("smp_idle_poll: waker busy %d.%d ms after each wakeup; the woken "
         "process started after avg %d us, max %d us (%d of %d rounds)\n",
         (int)(T / 10000), (int)(T / 1000 % 10), (int)(avg / 10),
         (int)(max / 10), n, rounds);
  CHECK(avg * 4 <= T,
        "a process woken onto an idle cpu waited %d us on average (the "
        "waker's cpu was busy for %d us): the idle cpu did not pick it up",
        (int)(avg / 10), (int)(T / 10));
}

//
// smp_contention: run-queue lock contention under a scheduling-heavy
// workload. Only reports numbers (compare policies with
// tools/sched-compare); always passes.
//

static int
churn_child(int i)
{
  if (i % 2)
    io_loop(15);
  else
    spin_ticks(5);
  return 0;
}

static void
test_smp_contention(void)
{
  need_smp();
  struct cpustat before[SR_MAXCPU], after[SR_MAXCPU];
  int n = 4 * ncpu();
  uint64 spins = 0, picks = 0, steals = 0;

  getschedstat(before, SR_MAXCPU);
  CHECK(spawn(n, churn_child, 0) == n, "spawn");
  CHECK(reap(n, 0, 0) == n, "reap");
  getschedstat(after, SR_MAXCPU);
  for (int c = 0; c < ncpu(); c++) {
    spins += after[c].rq_spins - before[c].rq_spins;
    picks += after[c].picks - before[c].picks;
    steals += after[c].steals - before[c].steals;
  }
  printf("smp_contention: policy=%s ncpu=%d picks=%d steals=%d rq_spins=%d "
         "spins_per_pick=%d\n",
         params()->policy, params()->ncpu, (int)picks, (int)steals, (int)spins,
         picks ? (int)(spins / picks) : 0);
}

//
// smp_stress: forks, exits, sleeps, wakeups, pipes and kills on all cpus
// for a while. Nothing may be lost, hang or crash.
//

static int
stress_worker(int w)
{
  int rounds = 0;
  char c;

  while (uptime() < deadline) {
    int kind = (rounds + w) % 4, st = -2, fd[2];
    int pid;
    switch (kind) {
    case 0: // cpu burst
      pid = fork();
      CHECK(pid >= 0, "fork");
      if (pid == 0) {
        burn(200 + 50 * w);
        exit(10 + w);
      }
      CHECK(wait(&st) == pid && st == 10 + w, "worker %d: status %d", w, st);
      break;
    case 1: // sleep
      pid = fork();
      CHECK(pid >= 0, "fork");
      if (pid == 0) {
        pause(1 + rounds % 2);
        exit(20 + w);
      }
      CHECK(wait(&st) == pid && st == 20 + w, "worker %d: status %d", w, st);
      break;
    case 2: // ping-pong
      CHECK(pipe(fd) == 0, "pipe");
      int back[2];
      CHECK(pipe(back) == 0, "pipe");
      pid = fork();
      CHECK(pid >= 0, "fork");
      if (pid == 0) {
        close(fd[1]);
        close(back[0]);
        for (int i = 0; i < 20; i++) {
          if (read(fd[0], &c, 1) != 1)
            exit(98);
          c++;
          if (write(back[1], &c, 1) != 1)
            exit(99);
        }
        exit(0);
      }
      close(fd[0]);
      close(back[1]);
      for (int i = 0; i < 20; i++) {
        c = i;
        CHECK(write(fd[1], &c, 1) == 1, "write");
        CHECK(read(back[0], &c, 1) == 1 && c == i + 1, "ping-pong %d", i);
      }
      close(fd[1]);
      close(back[0]);
      CHECK(wait(&st) == pid && st == 0, "worker %d: status %d", w, st);
      break;
    case 3: // kill a running process
      pid = fork();
      CHECK(pid >= 0, "fork");
      if (pid == 0) {
        for (;;)
          burn(100);
      }
      pause(1);
      CHECK(kill(pid) == 0, "kill");
      CHECK(wait(&st) == pid && st == -1, "worker %d: killed status %d", w, st);
      break;
    }
    rounds++;
  }
  return rounds > 0 ? 0 : 1;
}

static int
count_procs(void)
{
  static struct pinfo pi[64];
  return getpinfo(0, pi, 64);
}

static void
test_smp_stress(void)
{
  need_smp();
  int n = 2 * ncpu(), pids[MAXW], st[MAXW];
  int before = count_procs();

  deadline = uptime() + 60;
  CHECK(spawn(n, stress_worker, pids) == n, "spawn");
  CHECK(reap(n, pids, st) == n, "reap");
  for (int i = 0; i < n; i++)
    CHECK(st[i] == 0, "worker %d exited with %d", i, st[i]);
  int after = count_procs();
  CHECK(after == before, "%d processes before, %d after", before, after);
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
// Per-cpu queues without stealing leave new processes on idle cpus until
// their next tick: by design, so smp_forkwait does not apply.
static int
if_not_nosteal(struct sched_params *sp)
{
  return !sp->percpu || sp->steal;
}
static int
if_steal(struct sched_params *sp)
{
  return sp->percpu && sp->steal;
}
static int
if_steal_mlfq(struct sched_params *sp)
{
  return sp->percpu && sp->steal && sp->nlevels >= 2;
}
static int
if_affine(struct sched_params *sp)
{
  return sp->percpu && sp->wake_affine;
}
static int
if_percpu_mlfq(struct sched_params *sp)
{
  return sp->percpu && sp->nlevels >= 2;
}
// Without wakeup affinity the woken process goes to the least-loaded cpu,
// which may have been asleep for long; then only stealing (by the cpus
// that are polling) picks it up quickly.
static int
if_poll(struct sched_params *sp)
{
  return sp->percpu && sp->idle_poll > 0 && (sp->wake_affine || sp->steal);
}
static int
if_boost(struct sched_params *sp)
{
  return sp->nlevels >= 2 && sp->boost_interval > 0;
}

struct test tests[] = {
  {"smp_balance", test_smp_balance, always},
  {"smp_steal", test_smp_steal, if_steal},
  {"smp_steal_prio", test_smp_steal_prio, if_steal_mlfq},
  {"smp_affinity", test_smp_affinity, if_affine},
  {"smp_local_preempt", test_smp_local_preempt, if_percpu_mlfq},
  {"smp_boost", test_smp_boost, if_boost},
  {"smp_forkwait", test_smp_forkwait, if_not_nosteal},
  {"smp_idle_poll", test_smp_idle_poll, if_poll},
  {"smp_contention", test_smp_contention, always},
  {"smp_stress", test_smp_stress, always},
};

int
main(int argc, char *argv[])
{
  struct sched_params *sp = params();
  char *only = argc > 1 ? argv[1] : 0;
  int run = 0, ok = 0;

  printf("smptest: policy=%s ncpu=%d percpu=%d steal=%d wake_affine=%d "
         "levels=%d boost=%d\n",
         sp->policy, sp->ncpu, sp->percpu, sp->steal, sp->wake_affine,
         sp->nlevels, sp->boost_interval);
  for (int i = 0; i < NELEM(tests); i++) {
    if (only ? strcmp(tests[i].name, only) != 0 : !tests[i].applies(sp))
      continue;
    run++;
    ok += run_test(tests[i].name, tests[i].fn);
  }
  if (ok == run)
    printf("smptest: ALL %d TESTS PASSED\n", run);
  else
    printf("smptest: %d/%d tests passed\n", ok, run);
  exit(ok == run ? 0 : 1);
}
