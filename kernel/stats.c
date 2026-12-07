#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "riscv.h"
#include "defs.h"
#include "proc.h"

extern pagetable_t kernel_pagetable;

static pte_t *
pgpte(pagetable_t pagetable, uint64 va)
{
  return walk(pagetable, va, 0);
}

uint64
sys_pgpte(void)
{
  uint64 va;
  struct proc *p = myproc();

  argaddr(0, &va);
  if (va >= MAXVA)
    return 0;
  pte_t *pte = pgpte(p->pagetable, va);
  if (pte != 0)
    return (uint64)*pte;
  return 0;
}

static void
cnt_level(pagetable_t pagetable, uint64 *nsuper, uint64 *n2, uint64 va_start,
          int level)
{
  int n = (level == 3) ? 1 : 512;

  for (int i = 0; i < n; i++) {
    pte_t pte = pagetable[i];
    if (pte & PTE_V) {
      uint64 va = (((uint64)i) << PXSHIFT(level)) + va_start;
      uint64 child = PTE2PA(pte);
      if (level > 0) {
        if (!PTE_LEAF(pte)) {
          cnt_level((pagetable_t)child, nsuper, n2, va, level - 1);
        } else {
          *nsuper += 1;
        }
      } else {
        *n2 += 1;
      }
    }
  }
}

uint64
sys_ksupernpte(void)
{
  struct proc *p;
  uint64 as, an;
  uint64 s = 0, n = 0;

  cnt_level(kernel_pagetable, &s, &n, 0, 2);

  p = myproc();
  argaddr(0, &as);
  argaddr(1, &an);

  if (copyout(p->pagetable, p->sz, as, (char *)&s, sizeof(uint64)) < 0)
    return -1;
  if (copyout(p->pagetable, p->sz, an, (char *)&n, sizeof(uint64)) < 0)
    return -1;

  return 0;
}
