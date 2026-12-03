// Helpers for scheduler tests. Tests use only the observation interface
// (kernel/schedinfo.h), never policy internals.

#ifndef SCHEDLIB_H
#define SCHEDLIB_H

#include "kernel/schedinfo.h"

#ifndef NELEM
#define NELEM(x) (sizeof(x) / sizeof((x)[0]))
#endif

// Process states, matching enum procstate in kernel/proc.h.
#define PS_UNUSED   0
#define PS_USED     1
#define PS_SLEEPING 2
#define PS_RUNNABLE 3
#define PS_RUNNING  4
#define PS_ZOMBIE   5

// Name of the current test, used by CHECK/test_ok.
extern char *sl_test;
// If set, called by a failing CHECK after the failure message (e.g. to
// print the scheduling timeline of a traced test).
extern void (*sl_on_fail)(void);

// Fail the current test: print "test <name>: FAIL: ..." and exit(1).
#define CHECK(cond, ...)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      printf("test %s: FAIL: ", sl_test);                                      \
      printf(__VA_ARGS__);                                                     \
      printf(" [%s:%d]\n", __FILE__, __LINE__);                                \
      if (sl_on_fail)                                                          \
        sl_on_fail();                                                          \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)

// Run fn(arg) as test `name` in a child process, so that a failing CHECK
// or a crash only fails that test. Prints "test <name>: OK" on success.
// Returns 1 on success, 0 on failure.
int run_test(char *name, void (*fn)(void));

// Information about the current process.
int self_pinfo(struct pinfo *out);
uint64 self_runticks(void);
int pinfo_of(int pid, struct pinfo *out);

// Burn cpu until this process has been charged n more ticks.
void spin_ticks(int n);
// Burn cpu until the global tick clock has advanced by n ticks.
void spin_until(int n);
// Do a little work, then pause(1), iters times (an I/O-bound process).
void io_loop(int iters);
// Burn roughly `units` units of cpu time without any system call.
void burn(int units);

// Fork n children; child i runs fn(i) and then exits with fn's return
// value. pids (may be 0) receives the children's pids.
// Returns the number of children created.
int spawn(int n, int (*fn)(int), int *pids);
// Wait for n children; if statuses is not 0, store exit statuses in the
// order the children were spawned (pids must be given). Returns the number
// of children reaped.
int reap(int n, int *pids, int *statuses);

// Scheduler parameters (cached after the first call).
struct sched_params *params(void);

// Trace helpers.
void trace_start(void);
// Stop tracing and move up to max events into buf. Returns the number of
// events, or -1 if events were dropped. If a CHECK fails afterwards, the
// schedule in buf is printed (see trace_report_on_fail).
int trace_stop(struct sched_event *buf, int max);
// From now on, a failing CHECK also prints the timeline and process table
// of these events (trace_stop() calls this automatically).
void trace_report_on_fail(struct sched_event *ev, int n);
// Check the trace invariants: a pid never runs on two cpus at once, a cpu
// never runs two pids at once, and stop events match the run's cpu.
// Returns 0 if they hold; otherwise prints the violation and returns -1.
int trace_check_runs(struct sched_event *ev, int n);

// Does s start with prefix?
int startswith(const char *s, const char *prefix);

// Jain's fairness index of x[0..n-1], scaled by 1000 (1000 = perfectly
// fair).
int jain_index(uint64 *x, int n);

#endif
