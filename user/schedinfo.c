// schedinfo: print scheduler parameters, per-cpu statistics and
// per-process scheduling information.
//
//   schedinfo        everything
//   schedinfo -p     parameters only

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/schedlib.h"

static char *states[] = {"unused", "used", "sleep", "runble", "run", "zombie"};

static void
print_params(void)
{
  struct sched_params *sp = params();

  printf("policy=%s ncpu=%d tick_interval=%d timeslice=%d preemptive=%d\n",
         sp->policy, sp->ncpu, sp->tick_interval, sp->timeslice,
         sp->preemptive);
  printf("prio: min=%d max=%d default=%d aging_interval=%d\n", sp->prio_min,
         sp->prio_max, sp->prio_default, sp->aging_interval);
  if (sp->nlevels > 0) {
    printf("mlfq: levels=%d boost_interval=%d slices=", sp->nlevels,
           sp->boost_interval);
    for (int i = 0; i < sp->nlevels && i < SCHED_MAXLEVELS; i++)
      printf("%d ", sp->level_slice[i]);
    printf("\n");
  }
  if (sp->percpu)
    printf("percpu: steal=%d wake_affine=%d idle_poll=%d\n", sp->steal,
           sp->wake_affine, sp->idle_poll);
}

static void
print_cpus(void)
{
  static struct cpustat cs[64];
  int n = getschedstat(cs, 64);

  printf("cpu  picks  idle  busy  steals  rq_spins  preempts\n");
  for (int i = 0; i < n; i++)
    printf("%d    %ld  %ld  %ld  %ld  %ld  %ld\n", i, cs[i].picks,
           cs[i].idle_ticks, cs[i].busy_ticks, cs[i].steals, cs[i].rq_spins,
           cs[i].preempts);
}

static void
print_procs(void)
{
  static struct pinfo pi[64];
  int n = getpinfo(0, pi, 64);

  printf("pid  state   prio  lvl  cpu  run  wait  nsched  preempt  migr  "
         "name\n");
  for (int i = 0; i < n; i++) {
    struct pinfo *p = &pi[i];
    char *st = (p->state >= 0 && p->state < 6) ? states[p->state] : "?";
    printf("%d  %s  %d  %d  %d  %ld  %ld  %ld  %ld  %ld  %s\n", p->pid, st,
           p->prio, p->level, p->last_cpu, p->runticks, p->waitticks, p->nsched,
           p->npreempt, p->migrations, p->name);
  }
}

int
main(int argc, char *argv[])
{
  print_params();
  if (argc > 1 && strcmp(argv[1], "-p") == 0)
    exit(0);
  print_cpus();
  print_procs();
  exit(0);
}
