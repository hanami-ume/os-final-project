// mlfqtest: L2 tests for multi-level feedback queue scheduling (run with
// CPUS=1). See doc/testing.md. Expectations are computed from
// getschedparams() (number of levels, per-level allotment, boost
// interval), so the tests work for any setting of those parameters.
//
//   mlfqtest           run all tests that apply to the current parameters
//   mlfqtest <name>    run test <name>
//
// A periodic boost moves every process back to level 0 at a moment the
// tests do not control; tests that could be disturbed by it recognize
// boosts in the trace (EV_BOOST) and only judge the parts in between.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"

#define MAXEV 8192
static struct sched_event ev[MAXEV];

static int deadline;

static int
nlevels(void)
{
  return params()->nlevels;
}

static int
slice(int level)
{
  return params()->level_slice[level];
}

static int
bottom(void)
{
  return nlevels() - 1;
}

// Ticks a cpu-bound process needs to sink from level 0 to the bottom.
static int
chain_ticks(void)
{
  int t = 0;
  for (int k = 0; k < bottom(); k++)
    t += slice(k);
  return t;
}

static void
need_mlfq(int minlevels)
{
  struct sched_params *sp = params();

  CHECK(sp->ncpu == 1, "mlfqtest needs CPUS=1 (ncpu=%d)", sp->ncpu);
  CHECK(sp->nlevels >= minlevels,
        "needs an MLFQ policy with >= %d levels "
        "(nlevels=%d)",
        minlevels, sp->nlevels);
  for (int k = 0; k < sp->nlevels; k++)
    CHECK(sp->level_slice[k] >= 1, "level_slice[%d] = %d", k,
          sp->level_slice[k]);
}

static int
my_level(void)
{
  struct pinfo pi;
  CHECK(self_pinfo(&pi) == 0, "getpinfo");
  return pi.level;
}

static int
level_of(int pid)
{
  struct pinfo pi;
  if (pinfo_of(pid, &pi) < 0)
    return -1;
  return pi.level;
}

static int
hog_child(int i)
{
  while (uptime() < deadline)
    burn(50);
  return 0;
}

static int
count(int nev, int pid, int type)
{
  int c = 0;
  for (int i = 0; i < nev; i++)
    if (ev[i].pid == pid && ev[i].type == type)
      c++;
  return c;
}

static int
find(int nev, int from, int pid, int type)
{
  for (int i = from; i < nev; i++)
    if (ev[i].pid == pid && ev[i].type == type)
      return i;
  return -1;
}

static int
stop_trace(void)
{
  int nev = trace_stop(ev, MAXEV);
  CHECK(nev > 0, "trace empty or dropped events (n=%d)", nev);
  CHECK(trace_check_runs(ev, nev) == 0, "run intervals inconsistent");
  return nev;
}

static int
report_level_child(int i)
{
  return my_level();
}

// A new process starts at the top level: it runs at once (within the
// tick), ahead of cpu-bound processes that have sunk to the bottom.
static void
test_mlfq_new_top(void)
{
  struct sched_params *sp = params();
  int hogs[2];
  int half = sp->tick_interval / 2;

  need_mlfq(2);
  deadline = uptime() + 10 * chain_ticks() + 3 * sp->boost_interval + 100;
  CHECK(spawn(2, hog_child, hogs) == 2, "spawn");

  int tries;
  for (tries = 0; tries < 5; tries++) {
    // Wait until both hogs are at the bottom.
    int t0 = uptime();
    while (!(level_of(hogs[0]) == bottom() && level_of(hogs[1]) == bottom())) {
      CHECK(uptime() - t0 < 4 * chain_ticks() + sp->boost_interval + 20,
            "cpu-bound processes did not reach the bottom level %d (levels "
            "%d, %d)",
            bottom(), level_of(hogs[0]), level_of(hogs[1]));
      pause(1);
    }

    trace_start();
    int pid = fork();
    CHECK(pid >= 0, "fork");
    if (pid == 0)
      exit(report_level_child(0));
    int st;
    CHECK(wait(&st) == pid, "wait");
    int nev = stop_trace();

    int new = find(nev, 0, pid, EV_NEW);
    int run = find(nev, 0, pid, EV_RUN);
    CHECK(new >= 0 && run >= 0, "missing events for pid %d", pid);
    int boosted = 0;
    for (int i = 0; i < run; i++)
      if (ev[i].type == EV_BOOST)
        boosted = 1;
    if (boosted)
      continue; // the hogs were moved to level 0 too; try again

    // It may have been demoted by a tick while it ran.
    int start = st - count(nev, pid, EV_DEMOTE);
    CHECK(start == 0, "new process pid %d started at level %d, expected 0", pid,
          start);
    int lat = ev[run].time - ev[new].time;
    CHECK(lat < half,
          "new process waited %d.%d ticks before running, behind processes "
          "at the bottom level",
          lat / sp->tick_interval, lat * 10 / sp->tick_interval % 10);
    break;
  }
  CHECK(tries < 5, "a boost happened during every attempt");
  for (int i = 0; i < 2; i++)
    kill(hogs[i]);
  reap(2, 0, 0);
}

// A cpu-bound process sinks one level each time it uses up the allotment
// of its level: DEMOTE events to 1, 2, ..., bottom, the k-th coming
// exactly level_slice[k-1] ticks after the previous one.
static void
test_mlfq_demote(void)
{
  struct sched_params *sp = params();
  int pid, chains = 0;

  need_mlfq(2);
  CHECK(sp->boost_interval == 0 || sp->boost_interval > chain_ticks() + 2,
        "boost interval %d too short to sink to the bottom (%d ticks)",
        sp->boost_interval, chain_ticks());
  int run = chain_ticks() + 2 * slice(bottom()) + 2;
  if (sp->boost_interval > 0)
    run += sp->boost_interval;
  deadline = uptime() + run;
  trace_start();
  CHECK(spawn(1, hog_child, &pid) == 1, "spawn");
  CHECK(reap(1, 0, 0) == 1, "reap");
  int nev = stop_trace();

  int expect = 1;     // next expected level
  int last_tick = -1; // tick of the previous DEMOTE in this chain
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    if (e->type == EV_BOOST) {
      expect = 1;
      last_tick = -1;
    } else if (e->pid == pid && e->type == EV_DEMOTE) {
      CHECK(e->arg == expect,
            "pid %d was demoted to level %d, expected level %d", pid, e->arg,
            expect);
      if (last_tick >= 0)
        CHECK(e->tick - last_tick == slice(expect - 1),
              "pid %d spent %d ticks at level %d, its allotment is %d", pid,
              (int)(e->tick - last_tick), expect - 1, slice(expect - 1));
      if (expect == bottom())
        chains++;
      expect++;
      last_tick = e->tick;
    }
  }
  CHECK(chains >= 1, "pid %d never reached the bottom level %d", pid, bottom());
  CHECK(count(nev, pid, EV_DEMOTE) >= bottom(), "too few demotions");
}

// Processes at the bottom level take turns: each run there that ends in
// a preemption lasts exactly level_slice[bottom] ticks, and runs alternate.
// Levels are followed through the trace; only the time when both
// processes are at the bottom (and no boost has happened since) is judged.
static void
test_mlfq_bottom_rr(void)
{
  struct sched_params *sp = params();
  int hogs[2], lvl[2] = {0, 0}, start[2] = {-1, -1};
  int s = slice(bottom());

  need_mlfq(2);
  CHECK(sp->boost_interval == 0 ||
          sp->boost_interval > 2 * chain_ticks() + 3 * s + 2,
        "boost interval %d too short for this test", sp->boost_interval);
  // The test process sleeps in wait() (pause() would wake up at every
  // tick and preempt the hogs).
  deadline = uptime() + sp->boost_interval + 2 * chain_ticks() + 3 * s + 4;
  trace_start();
  CHECK(spawn(2, hog_child, hogs) == 2, "spawn");
  CHECK(reap(2, 0, 0) == 2, "reap");
  int nev = stop_trace();

  int judged = 0, last = -1;
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    if (e->type == EV_BOOST) {
      lvl[0] = lvl[1] = 0;
      start[0] = start[1] = -1;
      last = -1;
      continue;
    }
    int h = e->pid == hogs[0] ? 0 : e->pid == hogs[1] ? 1 : -1;
    if (h < 0)
      continue;
    int both = lvl[0] == bottom() && lvl[1] == bottom();
    if (e->type == EV_DEMOTE) {
      lvl[h] = e->arg;
    } else if (e->type == EV_RUN) {
      start[h] = both ? (int)e->tick : -1;
      if (both) {
        CHECK(last != h,
              "pid %d ran twice in a row at the bottom level while pid %d "
              "was waiting",
              e->pid, hogs[1 - h]);
        last = h;
      }
    } else if (e->type == EV_PREEMPT && start[h] >= 0 && both) {
      int len = e->tick - start[h];
      CHECK(len == s,
            "pid %d ran %d ticks at the bottom level before preemption, "
            "allotment %d",
            e->pid, len, s);
      judged++;
      start[h] = -1;
    } else if (EV_IS_STOP(e->type)) {
      start[h] = -1;
    }
  }
  CHECK(judged >= 2, "only %d runs at the bottom level could be judged",
        judged);
}

static int
io_child(int i)
{
  io_loop(80);
  return 0;
}

// An I/O-bound process (short bursts, then sleep) stays above cpu-bound
// processes: whenever it wakes up while all of them are at a lower level,
// it runs at once (rule 1). Levels are followed through the trace
// (EV_DEMOTE, EV_BOOST), so wakeups right after a boost, when everybody
// is at level 0, are not judged. Nor is a wakeup followed by a boost
// before it runs: the boost puts the cpu-bound processes at its level, and
// the rules do not say whether they queue in front of it or behind it.
static void
test_mlfq_io_stay(void)
{
  struct sched_params *sp = params();
  int hogs[3], io;
  int half = sp->tick_interval / 2;
  int lvl[3] = {0, 0, 0}, iolvl = 0;

  need_mlfq(2);
  deadline = uptime() + 400;
  trace_start();
  CHECK(spawn(3, hog_child, hogs) == 3, "spawn");
  CHECK(spawn(1, io_child, &io) == 1, "spawn");
  int st;
  while (wait(&st) != io) // the hogs only exit at the deadline
    ;
  int nev = stop_trace();
  for (int i = 0; i < 3; i++)
    kill(hogs[i]);
  reap(3, 0, 0);

  int judged = 0, late = 0, maxlat = 0, waking = 0;
  uint64 wake = 0;
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    if (e->type == EV_BOOST) {
      lvl[0] = lvl[1] = lvl[2] = iolvl = 0;
      waking = 0;
      continue;
    }
    if (e->type == EV_DEMOTE) {
      for (int h = 0; h < 3; h++)
        if (e->pid == hogs[h])
          lvl[h] = e->arg;
      if (e->pid == io) {
        iolvl = e->arg;
        CHECK(e->arg < bottom(),
              "the I/O-bound process pid %d sank to the bottom level", io);
      }
      continue;
    }
    if (e->pid != io)
      continue;
    if (e->type == EV_WAKE) {
      wake = e->time;
      waking = lvl[0] > iolvl && lvl[1] > iolvl && lvl[2] > iolvl;
    } else if (e->type == EV_RUN && waking) {
      int lat = e->time - wake;
      judged++;
      if (lat >= half)
        late++;
      if (lat > maxlat)
        maxlat = lat;
      waking = 0;
    }
  }
  CHECK(judged >= 10, "only %d wakeups could be judged", judged);
  CHECK(late == 0,
        "%d of %d wakeups of the I/O-bound process waited >= half a tick "
        "(max %d.%d ticks) although every cpu-bound process was at a lower "
        "level",
        late, judged, maxlat / sp->tick_interval,
        maxlat * 10 / sp->tick_interval % 10);
}

static int
io_until_child(int i)
{
  while (uptime() < deadline) {
    burn(10);
    pause(1);
  }
  return 0;
}

// Every boost_interval ticks all processes go back to level 0: boosts are
// boost_interval ticks apart, and after each one a cpu-bound process that
// had sunk to the bottom starts sinking again from level 0. Three I/O-bound
// processes wake up at every tick, so several processes are queued at
// level 0 when a boost happens (an early version of sched_mlfq.c looped
// forever in that case).
static void
test_mlfq_boost(void)
{
  struct sched_params *sp = params();
  int pid, ios[3], b = sp->boost_interval;

  need_mlfq(2);
  CHECK(b > 0, "needs a periodic boost (MLFQ_BOOST > 0)");
  CHECK(b > chain_ticks() + 2, "boost interval %d too short", b);
  deadline = uptime() + 2 * b + chain_ticks() + 4;
  trace_start();
  CHECK(spawn(1, hog_child, &pid) == 1, "spawn");
  CHECK(spawn(3, io_until_child, ios) == 3, "spawn");
  CHECK(reap(4, 0, 0) == 4, "reap");
  int nev = stop_trace();

  int nboost = 0, prev = -1, at_bottom = 0, checked = 0;
  for (int i = 0; i < nev; i++) {
    struct sched_event *e = &ev[i];
    if (e->type == EV_BOOST) {
      if (prev >= 0)
        CHECK(e->tick - prev == b, "boosts %d ticks apart, expected %d",
              (int)(e->tick - prev), b);
      prev = e->tick;
      nboost++;
      if (at_bottom) {
        // The next demotion of the hog must be to level 1.
        int d = find(nev, i, pid, EV_DEMOTE);
        int x = find(nev, i, pid, EV_EXIT);
        if (d >= 0 && (x < 0 || d < x)) {
          CHECK(ev[d].arg == 1,
                "after a boost, pid %d was demoted to level %d (expected 1: "
                "it should have been at level 0)",
                pid, ev[d].arg);
          checked++;
        }
      }
      at_bottom = 0;
    } else if (e->pid == pid && e->type == EV_DEMOTE && e->arg == bottom()) {
      at_bottom = 1;
    }
  }
  CHECK(nboost >= 2, "only %d boosts in %d ticks (interval %d)", nboost,
        2 * b + chain_ticks(), b);
  CHECK(checked >= 1, "no boost of a process at the bottom level observed");
}

// Tries to stay at a high level by sleeping just before using up the
// allotment of its level.
static int
gamer_child(int i)
{
  while (uptime() < deadline) {
    int s = slice(my_level());
    spin_ticks(s > 1 ? s - 1 : 1);
    pause(1);
  }
  return 0;
}

// Anti-gaming: the allotment of a level counts all the time used at that
// level, across sleeps; a process that always sleeps just before its
// slice ends still sinks to the bottom.
static void
test_mlfq_gaming(void)
{
  struct sched_params *sp = params();
  int pid;

  need_mlfq(3);
  // Generous bound on the time the gamer needs to reach the bottom: at
  // each level it runs its allotment plus one sleep per burst.
  int need = 0;
  for (int k = 0; k < bottom(); k++)
    need += 2 * slice(k) + 2;
  CHECK(sp->boost_interval == 0 || sp->boost_interval > need,
        "boost interval %d too short for this test (%d)", sp->boost_interval,
        need);
  deadline = uptime() + need + sp->boost_interval + 4;
  trace_start();
  CHECK(spawn(1, gamer_child, &pid) == 1, "spawn");
  CHECK(reap(1, 0, 0) == 1, "reap");
  int nev = stop_trace();

  int deepest = 0;
  for (int i = 0; i < nev; i++)
    if (ev[i].pid == pid && ev[i].type == EV_DEMOTE && ev[i].arg > deepest)
      deepest = ev[i].arg;
  CHECK(count(nev, pid, EV_SLEEP) >= 3, "the gamer did not sleep");
  CHECK(deepest == bottom(),
        "a process that sleeps just before its slice ends only sank to level "
        "%d (bottom %d): sleeping must not refill the allotment",
        deepest, bottom());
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
if_boost(struct sched_params *sp)
{
  return sp->boost_interval > 0;
}
static int
if_3levels(struct sched_params *sp)
{
  return sp->nlevels >= 3;
}

struct test tests[] = {
  {"mlfq_new_top", test_mlfq_new_top, always},
  {"mlfq_demote", test_mlfq_demote, always},
  {"mlfq_bottom_rr", test_mlfq_bottom_rr, always},
  {"mlfq_io_stay", test_mlfq_io_stay, always},
  {"mlfq_boost", test_mlfq_boost, if_boost},
  {"mlfq_gaming", test_mlfq_gaming, if_3levels},
};

int
main(int argc, char *argv[])
{
  struct sched_params *sp = params();
  char *only = argc > 1 ? argv[1] : 0;
  int run = 0, ok = 0;

  printf("mlfqtest: policy=%s ncpu=%d levels=%d slices=", sp->policy, sp->ncpu,
         sp->nlevels);
  for (int k = 0; k < sp->nlevels; k++)
    printf("%s%d", k ? "," : "", sp->level_slice[k]);
  printf(" boost=%d\n", sp->boost_interval);
  for (int i = 0; i < NELEM(tests); i++) {
    if (only ? strcmp(tests[i].name, only) != 0 : !tests[i].applies(sp))
      continue;
    run++;
    ok += run_test(tests[i].name, tests[i].fn);
  }
  if (ok == run)
    printf("mlfqtest: ALL %d TESTS PASSED\n", run);
  else
    printf("mlfqtest: %d/%d tests passed\n", ok, run);
  exit(ok == run ? 0 : 1);
}
