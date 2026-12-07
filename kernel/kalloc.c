// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

// Per-CPU freelist allocator (lab7) with two-pass cross-CPU page stealing.
// Each CPU owns an isolated cache-line-aligned freelist and free-page count.
// At most one kmem[i].lock is ever held at once to prevent steal deadlocks.
#define LOCAL_RESERVE 8

struct {
  struct spinlock lock;
  struct run *freelist;
  uint nfree;
} __attribute__((aligned(64))) kmem[NCPU];

void
kinit()
{
  for (int i = 0; i < NCPU; i++)
    initlock(&kmem[i].lock, "kmem");
  freerange(end, (void *)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char *)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char *)pa_end; p += PGSIZE)
    kfree(p);
}

// Free the page of physical memory pointed at by pa,
// returning it to the current CPU's freelist.
void
kfree(void *pa)
{
  struct run *r;

  if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run *)pa;

  push_off();
  int id = cpuid();
  acquire(&kmem[id].lock);
  r->next = kmem[id].freelist;
  kmem[id].freelist = r;
  __atomic_store_n(&kmem[id].nfree, kmem[id].nfree + 1, __ATOMIC_RELAXED);
  release(&kmem[id].lock);
  pop_off();
}

// Allocate one 4096-byte page of physical memory from the local CPU freelist,
// or steal excess pages from another CPU if local is empty.
void *
kalloc(void)
{
  struct run *r;

  push_off();
  int id = cpuid();
  acquire(&kmem[id].lock);
  r = kmem[id].freelist;
  if (r) {
    kmem[id].freelist = r->next;
    __atomic_store_n(&kmem[id].nfree, kmem[id].nfree - 1, __ATOMIC_RELAXED);
  }
  release(&kmem[id].lock);

  // Pass 0 leaves LOCAL_RESERVE pages on the donor; pass 1 drains last pages.
  for (int pass = 0; !r && pass < 2; pass++) {
    uint reserve = pass == 0 ? LOCAL_RESERVE : 0;
    for (int offset = 1; !r && offset < NCPU; offset++) {
      int donor = (id + offset) % NCPU;
      if (__atomic_load_n(&kmem[donor].nfree, __ATOMIC_RELAXED) <= reserve)
        continue;
      acquire(&kmem[donor].lock);
      uint available = __atomic_load_n(&kmem[donor].nfree, __ATOMIC_RELAXED);
      uint count = 0;
      if (available > reserve) {
        count = available - reserve;
        if (reserve) {
          // Walk only the short retained prefix, not the stolen batch.
          struct run *last = kmem[donor].freelist;
          for (uint n = 1; n < reserve; n++)
            last = last->next;
          r = last->next;
          last->next = 0;
        } else {
          r = kmem[donor].freelist;
          kmem[donor].freelist = 0;
        }
        __atomic_store_n(&kmem[donor].nfree, reserve, __ATOMIC_RELAXED);
      }
      release(&kmem[donor].lock);
      if (r) {
        acquire(&kmem[id].lock);
        kmem[id].freelist = r->next;
        __atomic_store_n(&kmem[id].nfree, count - 1, __ATOMIC_RELAXED);
        release(&kmem[id].lock);
      }
    }
  }
  pop_off();

  if (r)
    memset((char *)r, 5, PGSIZE); // fill with junk
  return (void *)r;
}

// Return the amount of free physical memory in bytes across all CPUs.
uint64
freemem(void)
{
  uint64 pages = 0;

  for (int i = 0; i < NCPU; i++) {
    acquire(&kmem[i].lock);
    pages += kmem[i].nfree;
    release(&kmem[i].lock);
  }
  return pages * PGSIZE;
}
