// Scheduling reports built from a trace (kernel/schedinfo.h events):
// per-cpu timelines, per-process and per-cpu tables, and a one-line
// summary. Used by schedviz and by tests (to show what happened when a
// test fails).
//
// All times are computed from the fine-grained `time` field of the events
// (RISC-V time CSR) and printed in ticks with one decimal.

#ifndef SCHEDREPORT_H
#define SCHEDREPORT_H

#include "kernel/schedinfo.h"

#define SR_MAXPROC 64
#define SR_MAXCPU  8

struct sr_proc {
  int pid;
  char sym;                 // symbol in the timeline
  char role[8];             // set by sr_set_role(), "" if unknown
  int state;                // internal
  int cur_cpu;              // internal
  uint64 mark;              // internal: time of the last state change
  uint64 run;               // time spent running
  uint64 wait;              // time spent runnable
  uint64 percpu[SR_MAXCPU]; // running time on each cpu
  uint64 t_new;             // time it became runnable for the first time
  uint64 t_first;           // time it first ran
  int has_new, has_first;
  int nruns;      // times it was picked
  int npreempt;   // times it was preempted
  int nsleep;     // times it went to sleep
  int migrations; // consecutive runs on different cpus
  int last_cpu;
  int exited;
};

struct sr_cpu {
  uint64 busy; // time running some process
  int picks;
  int steals;
  int preempts;
};

struct sr_report {
  int ncpu;
  int tick_interval; // time units per tick
  uint64 t0, t1;     // time window covered by the trace
  uint64 tick0;      // global tick at t0
  int nproc;
  struct sr_proc p[SR_MAXPROC];
  struct sr_cpu c[SR_MAXCPU];
  struct sched_event *ev;
  int nev;
};

// Analyze n events. ncpu and tick_interval come from getschedparams().
void sr_analyze(struct sr_report *r, struct sched_event *ev, int n, int ncpu,
                int tick_interval);
// Label a pid (e.g. "cpu", "io") in tables and legends.
void sr_set_role(struct sr_report *r, int pid, char *role);
struct sr_proc *sr_find(struct sr_report *r, int pid);

// Per-cpu timeline, one column per tick (or more if the trace is long),
// wrapped every `width` columns. Each cell shows the process that ran the
// longest in it; '.' means idle.
void sr_print_timeline(struct sr_report *r, int width);
// Per-process table (only processes with a role if roles_only).
void sr_print_procs(struct sr_report *r, int roles_only);
// Per-cpu table. before/after (may be 0) are getschedstat() snapshots
// taken around the traced run, for the counters that are not in the trace.
void sr_print_cpus(struct sr_report *r, struct cpustat *before,
                   struct cpustat *after);
// Everything above.
void sr_print_all(struct sr_report *r, struct cpustat *before,
                  struct cpustat *after);

// Raw events, one per line ("EV time tick cpu pid type arg"), for host
// tools (tools/sched-viz.py).
void sr_dump(struct sr_report *r);

// Summary metrics over the processes that have a role.
struct sr_summary {
  int nproc;
  int util;        // average cpu utilization, percent
  int jain;        // Jain index of running time, x1000
  uint64 avg_resp; // average response time (first run - creation)
  uint64 avg_wait; // average time spent runnable
  int migrations;  // total
  int switches;    // total picks
  int steals;      // total
};
void sr_summarize(struct sr_report *r, struct sr_summary *s);

// Format x time units as ticks with one decimal into buf; returns buf.
char *sr_ticks(struct sr_report *r, uint64 x, char *buf);

#endif
