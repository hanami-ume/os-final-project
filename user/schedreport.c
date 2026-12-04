#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedreport.h"

// States of a process while replaying the trace.
#define ST_UNKNOWN  0
#define ST_RUNNABLE 1
#define ST_RUNNING  2
#define ST_SLEEPING 3
#define ST_EXITED   4

static char symbols[] =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

//
// Output helpers. xv6's printf writes one character per system call and
// has no field widths, so lines are built in a buffer and written at once.
//

static char line[512];
static int linelen;

static void
lput(char *s)
{
  while (*s && linelen < sizeof(line) - 2)
    line[linelen++] = *s++;
}

static void
lputc(char c)
{
  if (linelen < sizeof(line) - 2)
    line[linelen++] = c;
}

static void
lflush(void)
{
  line[linelen++] = '\n';
  write(1, line, linelen);
  linelen = 0;
}

static char *
itoa(uint64 x, char *buf)
{
  char tmp[24];
  int i = 0, j = 0;

  do {
    tmp[i++] = '0' + x % 10;
    x /= 10;
  } while (x);
  while (i > 0)
    buf[j++] = tmp[--i];
  buf[j] = 0;
  return buf;
}

// Append s right-aligned in a field of width w.
static void
lcol(char *s, int w)
{
  for (int n = strlen(s); n < w; n++)
    lputc(' ');
  lput(s);
}

static void
lcoli(uint64 x, int w)
{
  char buf[24];
  lcol(itoa(x, buf), w);
}

// Append s left-aligned in a field of width w.
static void
lcoll(char *s, int w)
{
  int n = strlen(s);
  lput(s);
  for (; n < w; n++)
    lputc(' ');
}

char *
sr_ticks(struct sr_report *r, uint64 x, char *buf)
{
  uint64 tenths = (x * 10 + r->tick_interval / 2) / r->tick_interval;
  char a[24], b[24];

  itoa(tenths / 10, a);
  itoa(tenths % 10, b);
  strcpy(buf, a);
  buf[strlen(buf) + 1] = 0;
  buf[strlen(buf)] = '.';
  strcpy(buf + strlen(buf), b);
  return buf;
}

static void
lcolt(struct sr_report *r, uint64 x, int w)
{
  char buf[32];
  lcol(sr_ticks(r, x, buf), w);
}

//
// Analysis.
//

struct sr_proc *
sr_find(struct sr_report *r, int pid)
{
  for (int i = 0; i < r->nproc; i++)
    if (r->p[i].pid == pid)
      return &r->p[i];
  return 0;
}

static struct sr_proc *
getproc(struct sr_report *r, int pid)
{
  struct sr_proc *p = sr_find(r, pid);

  if (p || r->nproc >= SR_MAXPROC)
    return p;
  p = &r->p[r->nproc];
  memset(p, 0, sizeof(*p));
  p->pid = pid;
  p->sym = r->nproc < sizeof(symbols) - 1 ? symbols[r->nproc] : '*';
  p->last_cpu = -1;
  p->cur_cpu = -1;
  r->nproc++;
  return p;
}

void
sr_set_role(struct sr_report *r, int pid, char *role)
{
  struct sr_proc *p = sr_find(r, pid);

  if (p) {
    strcpy(p->role, "");
    for (int i = 0; role[i] && i < sizeof(p->role) - 1; i++) {
      p->role[i] = role[i];
      p->role[i + 1] = 0;
    }
  }
}

// p stops running at time t.
static void
stop_running(struct sr_report *r, struct sr_proc *p, uint64 t)
{
  if (p->state == ST_RUNNING && p->cur_cpu >= 0 && p->cur_cpu < SR_MAXCPU) {
    uint64 d = t - p->mark;
    p->run += d;
    p->percpu[p->cur_cpu] += d;
    r->c[p->cur_cpu].busy += d;
  }
}

void
sr_analyze(struct sr_report *r, struct sched_event *ev, int n, int ncpu,
           int tick_interval)
{
  memset(r, 0, sizeof(*r));
  r->ncpu = ncpu < SR_MAXCPU ? ncpu : SR_MAXCPU;
  r->tick_interval = tick_interval > 0 ? tick_interval : 1;
  r->ev = ev;
  r->nev = n;
  if (n == 0)
    return;
  r->t0 = ev[0].time;
  r->t1 = ev[n - 1].time;
  r->tick0 = ev[0].tick;

  for (int i = 0; i < n; i++) {
    struct sched_event *e = &ev[i];
    int cpu = e->cpu < SR_MAXCPU ? e->cpu : 0;
    uint64 t = e->time;

    if (e->type == EV_STEAL)
      r->c[cpu].steals++;
    if (e->pid <= 0)
      continue;
    struct sr_proc *p = getproc(r, e->pid);
    if (p == 0)
      continue;

    switch (e->type) {
    case EV_NEW:
      p->state = ST_RUNNABLE;
      p->mark = t;
      p->t_new = t;
      p->has_new = 1;
      break;
    case EV_WAKE:
      p->state = ST_RUNNABLE;
      p->mark = t;
      break;
    case EV_RUN:
      if (p->state == ST_RUNNABLE)
        p->wait += t - p->mark;
      if (p->last_cpu >= 0 && p->last_cpu != cpu)
        p->migrations++;
      p->last_cpu = cpu;
      if (!p->has_first) {
        p->t_first = t;
        p->has_first = 1;
      }
      p->nruns++;
      r->c[cpu].picks++;
      p->state = ST_RUNNING;
      p->cur_cpu = cpu;
      p->mark = t;
      break;
    case EV_PREEMPT:
    case EV_YIELD:
    case EV_SLEEP:
    case EV_EXIT:
      if (p->state == ST_UNKNOWN) {
        // It was running when tracing started.
        p->state = ST_RUNNING;
        p->cur_cpu = cpu;
        p->last_cpu = cpu;
        p->mark = r->t0;
      }
      stop_running(r, p, t);
      if (e->type == EV_PREEMPT) {
        p->npreempt++;
        r->c[cpu].preempts++;
      }
      if (e->type == EV_SLEEP)
        p->nsleep++;
      p->state = (e->type == EV_SLEEP)  ? ST_SLEEPING
                 : (e->type == EV_EXIT) ? ST_EXITED
                                        : ST_RUNNABLE;
      p->exited = (e->type == EV_EXIT);
      p->cur_cpu = -1;
      p->mark = t;
      break;
    }
  }

  // Close intervals still open at the end of the trace.
  for (int i = 0; i < r->nproc; i++) {
    struct sr_proc *p = &r->p[i];
    if (p->state == ST_RUNNING)
      stop_running(r, p, r->t1);
    else if (p->state == ST_RUNNABLE)
      p->wait += r->t1 - p->mark;
  }
}

//
// Timeline.
//

#define TL_MAXCOLS 240
#define TL_SLOTS   4

// For each cpu and column, the processes that ran in it and for how long.
static struct {
  short idx[TL_SLOTS];
  uint64 dur[TL_SLOTS];
} cell[SR_MAXCPU][TL_MAXCOLS];

static void
cell_add(int cpu, int col, int idx, uint64 d)
{
  int k, min = 0;

  for (k = 0; k < TL_SLOTS; k++) {
    if (cell[cpu][col].dur[k] > 0 && cell[cpu][col].idx[k] == idx) {
      cell[cpu][col].dur[k] += d;
      return;
    }
    if (cell[cpu][col].dur[k] < cell[cpu][col].dur[min])
      min = k;
  }
  if (d > cell[cpu][col].dur[min]) {
    cell[cpu][col].idx[min] = idx;
    cell[cpu][col].dur[min] = d;
  }
}

// Record that process idx ran on cpu during [s, e).
static void
tl_interval(struct sr_report *r, uint64 colw, int ncols, int cpu, int idx,
            uint64 s, uint64 e)
{
  while (s < e) {
    int col = (s - r->t0) / colw;
    if (col >= ncols)
      return;
    uint64 end = r->t0 + (uint64)(col + 1) * colw;
    if (end > e)
      end = e;
    cell_add(cpu, col, idx, end - s);
    s = end;
  }
}

void
sr_print_timeline(struct sr_report *r, int width)
{
  int running[SR_MAXCPU];  // proc index running on each cpu, or -1
  uint64 since[SR_MAXCPU]; // and since when
  uint64 span = r->t1 - r->t0;
  uint64 colw = r->tick_interval;
  int ncols;

  if (r->nev == 0) {
    printf("(empty trace)\n");
    return;
  }
  // One column per tick, unless the trace is too long.
  while (span / colw + 1 > TL_MAXCOLS)
    colw *= 2;
  ncols = span / colw + 1;
  if (width <= 0 || width > 100)
    width = 60;

  memset(cell, 0, sizeof(cell));
  for (int c = 0; c < SR_MAXCPU; c++)
    running[c] = -1;

  // Replay the run intervals per cpu.
  for (int i = 0; i < r->nev; i++) {
    struct sched_event *e = &r->ev[i];
    int cpu = e->cpu;
    if (cpu >= SR_MAXCPU || e->pid <= 0)
      continue;
    struct sr_proc *p = sr_find(r, e->pid);
    if (p == 0)
      continue;
    int idx = p - r->p;
    if (e->type == EV_RUN) {
      running[cpu] = idx;
      since[cpu] = e->time;
    } else if (EV_IS_STOP(e->type)) {
      uint64 s = (running[cpu] == idx) ? since[cpu] : r->t0;
      if (running[cpu] == idx || running[cpu] < 0)
        tl_interval(r, colw, ncols, cpu, idx, s, e->time);
      running[cpu] = -1;
    }
  }
  for (int c = 0; c < SR_MAXCPU; c++)
    if (running[c] >= 0)
      tl_interval(r, colw, ncols, c, running[c], since[c], r->t1);

  char buf[32];
  printf("timeline: 1 column = %s tick(s); letter = process, '.' = idle\n",
         sr_ticks(r, colw, buf));
  for (int start = 0; start < ncols; start += width) {
    int end = start + width < ncols ? start + width : ncols;
    // Tick scale.
    lput("tick ");
    for (int col = start; col < end; col++) {
      uint64 tk = (uint64)col * colw / r->tick_interval;
      if (col % 10 == 0) {
        char num[24];
        itoa(r->tick0 + tk, num);
        lput(num);
        col += strlen(num) - 1;
      } else {
        lputc(' ');
      }
    }
    lflush();
    for (int c = 0; c < r->ncpu; c++) {
      lput("cpu");
      lputc('0' + c);
      lput(" |");
      for (int col = start; col < end; col++) {
        int best = -1;
        uint64 bestd = 0, total = 0;
        for (int k = 0; k < TL_SLOTS; k++) {
          total += cell[c][col].dur[k];
          if (cell[c][col].dur[k] > bestd) {
            bestd = cell[c][col].dur[k];
            best = cell[c][col].idx[k];
          }
        }
        lputc(best >= 0 && total * 10 >= colw ? r->p[best].sym : '.');
      }
      lflush();
    }
  }

  // Legend.
  lput("legend:");
  for (int i = 0; i < r->nproc; i++) {
    char num[24];
    lputc(' ');
    lputc(r->p[i].sym);
    lputc('=');
    lput(itoa(r->p[i].pid, num));
    if (r->p[i].role[0]) {
      lputc('(');
      lput(r->p[i].role);
      lputc(')');
    }
    if (linelen > 70) {
      lflush();
      lput("       ");
    }
  }
  lflush();
}

//
// Tables.
//

void
sr_print_procs(struct sr_report *r, int roles_only)
{
  printf("processes (times in ticks; resp = first run - creation):\n");
  lcoll("sym", 4);
  lcoll("pid", 5);
  lcoll("role", 7);
  lcol("run", 7);
  lcol("wait", 7);
  lcol("resp", 6);
  lcol("runs", 6);
  lcol("preempt", 8);
  lcol("sleep", 6);
  lcol("migr", 5);
  for (int c = 0; c < r->ncpu; c++) {
    char h[8] = "  cpuX";
    h[5] = '0' + c;
    lcol(h, 7);
  }
  lflush();

  for (int i = 0; i < r->nproc; i++) {
    struct sr_proc *p = &r->p[i];
    if (roles_only && !p->role[0])
      continue;
    char sym[2] = {p->sym, 0};
    char num[24];
    lcoll(sym, 4);
    lcoll(itoa(p->pid, num), 5);
    lcoll(p->role[0] ? p->role : "-", 7);
    lcolt(r, p->run, 7);
    lcolt(r, p->wait, 7);
    if (p->has_new && p->has_first)
      lcolt(r, p->t_first - p->t_new, 6);
    else
      lcol("-", 6);
    lcoli(p->nruns, 6);
    lcoli(p->npreempt, 8);
    lcoli(p->nsleep, 6);
    lcoli(p->migrations, 5);
    for (int c = 0; c < r->ncpu; c++)
      lcolt(r, p->percpu[c], 7);
    lflush();
  }
}

void
sr_print_cpus(struct sr_report *r, struct cpustat *before,
              struct cpustat *after)
{
  uint64 span = r->t1 > r->t0 ? r->t1 - r->t0 : 1;

  printf("cpus (window %d ticks):\n", (int)(span / r->tick_interval));
  lcoll("cpu", 5);
  lcol("util", 6);
  lcol("busy", 7);
  lcol("picks", 7);
  lcol("preempt", 8);
  lcol("steals", 7);
  if (before && after)
    lcol("rq_spins", 10);
  lflush();
  for (int c = 0; c < r->ncpu; c++) {
    char num[24];
    lcoll(itoa(c, num), 5);
    itoa(r->c[c].busy * 100 / span, num);
    num[strlen(num) + 1] = 0;
    num[strlen(num)] = '%';
    lcol(num, 6);
    lcolt(r, r->c[c].busy, 7);
    lcoli(r->c[c].picks, 7);
    lcoli(r->c[c].preempts, 8);
    lcoli(r->c[c].steals, 7);
    if (before && after)
      lcoli(after[c].rq_spins - before[c].rq_spins, 10);
    lflush();
  }
}

void
sr_print_all(struct sr_report *r, struct cpustat *before, struct cpustat *after)
{
  sr_print_timeline(r, 60);
  printf("\n");
  sr_print_procs(r, 0);
  printf("\n");
  sr_print_cpus(r, before, after);
}

void
sr_dump(struct sr_report *r)
{
  char num[24];

  for (int i = 0; i < r->nev; i++) {
    struct sched_event *e = &r->ev[i];
    lput("EV ");
    lput(itoa(e->time, num));
    lputc(' ');
    lput(itoa(e->tick, num));
    lputc(' ');
    lput(itoa(e->cpu, num));
    lputc(' ');
    lput(itoa(e->pid, num));
    lputc(' ');
    lput(itoa(e->type, num));
    lputc(' ');
    if (e->arg < 0) {
      lputc('-');
      lput(itoa(-e->arg, num));
    } else {
      lput(itoa(e->arg, num));
    }
    lflush();
  }
}

void
sr_summarize(struct sr_report *r, struct sr_summary *s)
{
  uint64 span = r->t1 > r->t0 ? r->t1 - r->t0 : 1;
  uint64 sum = 0, sumsq = 0, busy = 0, resp = 0, wait = 0;
  int nresp = 0;

  memset(s, 0, sizeof(*s));
  for (int c = 0; c < r->ncpu; c++) {
    busy += r->c[c].busy;
    s->switches += r->c[c].picks;
    s->steals += r->c[c].steals;
  }
  s->util = busy * 100 / (span * (r->ncpu > 0 ? r->ncpu : 1));

  for (int i = 0; i < r->nproc; i++) {
    struct sr_proc *p = &r->p[i];
    if (!p->role[0])
      continue;
    s->nproc++;
    // Jain index over running time, in 1/1000 ticks to avoid overflow.
    uint64 unit = r->tick_interval / 1000 > 0 ? r->tick_interval / 1000 : 1;
    uint64 x = p->run / unit;
    sum += x;
    sumsq += x * x;
    wait += p->wait;
    s->migrations += p->migrations;
    if (p->has_new && p->has_first) {
      resp += p->t_first - p->t_new;
      nresp++;
    }
  }
  s->jain = sumsq ? (sum * sum * 1000) / (s->nproc * sumsq) : 1000;
  s->avg_resp = nresp ? resp / nresp : 0;
  s->avg_wait = s->nproc ? wait / s->nproc : 0;
}
