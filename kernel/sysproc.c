#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"
#include "sysinfo.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0; // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;

  argint(0, &n);
  argint(1, &t);
  addr = myproc()->sz;

  if (t == SBRK_EAGER || n < 0) {
    if (growproc(n) < 0) {
      return -1;
    }
  } else {
    // Lazily allocate memory for this process: increase its memory
    // size but don't allocate memory. If the processes uses the
    // memory, vmfault() will allocate it.
    if (addr + n < addr)
      return -1;
    if (addr + n > UTOP)
      return -1;
    myproc()->sz += n;
  }
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if (n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while (ticks - ticks0 < n) {
    if (killed(myproc())) {
      release(&tickslock);
      return -1;
    }
    sleep_prepare(&ticks);
    release(&tickslock);
    sleep();
    acquire(&tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

uint64
sys_trace(void)
{
  int mask;

  argint(0, &mask);
  myproc()->trace_mask = (uint)mask;
  return 0;
}

uint64
sys_sysinfo(void)
{
  uint64 addr;
  struct sysinfo info;
  struct proc *p = myproc();

  argaddr(0, &addr);
  info.freemem = freemem();
  info.nproc = nproc();
  if (copyout(p->pagetable, p->sz, addr, (char *)&info, sizeof(info)) < 0)
    return -1;
  return 0;
}

uint64
sys_interpose(void)
{
  int mask;
  char path[MAXPATH];
  struct proc *p = myproc();

  argint(0, &mask);
  if (argstr(1, path, sizeof(path)) < 0)
    return -1;
  // Once confined, a process cannot weaken or replace its sandbox policy.
  if (p->sandboxed)
    return -1;
  p->sandbox_mask = (uint)mask;
  safestrcpy(p->sandbox_path, path, sizeof(p->sandbox_path));
  p->sandboxed = 1;
  return 0;
}

uint64
sys_sigalarm(void)
{
  int interval;
  uint64 handler;

  argint(0, &interval);
  argaddr(1, &handler);
  if (interval < 0 || (interval > 0 && handler >= MAXVA))
    return -1;

  struct proc *p = myproc();
  p->alarm_interval = interval;
  p->alarm_handler = handler;
  p->alarm_ticks = 0;
  // Do not discard an active backup, even when called inside the handler.
  return 0;
}

uint64
sys_sigreturn(void)
{
  struct proc *p = myproc();

  if (!p->alarm_active)
    return -1;
  *p->trapframe = p->alarm_saved;
  p->alarm_active = 0;
  p->alarm_ticks = 0;
  // syscall() assigns our return value to p->trapframe->a0 after we return.
  return p->trapframe->a0;
}

uint64
sys_vmprint(void)
{
  vmprint(myproc()->pagetable);
  return 0;
}

uint64
sys_pgaccess(void)
{
  enum { MAX_ACCESS_PAGES = 256 };
  uchar bits[MAX_ACCESS_PAGES / 8];
  pte_t *entries[MAX_ACCESS_PAGES];
  uint64 start, out;
  int npages;
  struct proc *p = myproc();

  argaddr(0, &start);
  argint(1, &npages);
  argaddr(2, &out);
  if (npages < 0 || npages > MAX_ACCESS_PAGES || start >= MAXVA)
    return -1;
  if (npages == 0)
    return 0;
  start = PGROUNDDOWN(start);
  if ((uint64)npages > (MAXVA - start) / PGSIZE)
    return -1;
  int nbytes = (npages + 7) / 8;
  if (out >= MAXVA || (uint64)nbytes > MAXVA - out)
    return -1;

  // Validate every output page first: copyout alone could lazily allocate it.
  for (uint64 va = PGROUNDDOWN(out); va < out + nbytes; va += PGSIZE) {
    pte_t *pte = walk(p->pagetable, va, 0);
    if (pte == 0 ||
        (*pte & (PTE_V | PTE_U | PTE_W)) != (PTE_V | PTE_U | PTE_W) ||
        !PTE_LEAF(*pte))
      return -1;
  }
  // Validate the whole scan range before clearing any PTE_A bits.
  for (int i = 0; i < npages; i++) {
    entries[i] = walk(p->pagetable, start + (uint64)i * PGSIZE, 0);
    if (entries[i] == 0 || (*entries[i] & (PTE_V | PTE_U)) != (PTE_V | PTE_U) ||
        !PTE_LEAF(*entries[i]))
      return -1;
  }
  memset(bits, 0, sizeof(bits));
  for (int i = 0; i < npages; i++) {
    if (*entries[i] & PTE_A)
      bits[i / 8] |= 1U << (i % 8);
    *entries[i] &= ~PTE_A;
  }
  sfence_vma();
  return copyout(p->pagetable, p->sz, out, (char *)bits, nbytes);
}

uint64
sys_cpupin(void)
{
  struct proc *p = myproc();
  int cpu;

  argint(0, &cpu);
  if (cpu < 0 || cpu >= NCPU)
    return -1;
  int n = sched_ncpu();
  if (n < 1)
    n = 1;
  struct cpu *target = &cpus[cpu % n];
  acquire(&p->lock);
  p->pincpu = target;
  release(&p->lock);
  if (mycpu() != target)
    sched_yield(1); // ENQ_YIELD
  return 0;
}
