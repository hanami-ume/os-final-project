#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/memlayout.h"
#include "user/user.h"

// Keep the observed pages separate from code, stack, and bitmap accesses.
static volatile char pages[256 * PGSIZE] __attribute__((aligned(PGSIZE)));
static uchar output[2 * PGSIZE] __attribute__((aligned(PGSIZE)));

static void
check(int ok, char *message)
{
  if (!ok) {
    printf("pgtblextra: FAIL: %s\n", message);
    exit(1);
  }
}

static void
access_tests(void)
{
  int selected[] = {7, 8, 31, 32, 63, 64, 255};
  uchar expected[32] = {0};
  check(pgaccess((void *)pages, 256, output) == 0, "initial scan");
  for (int i = 0; i < sizeof(selected) / sizeof(selected[0]); i++) {
    pages[selected[i] * PGSIZE]++;
    expected[selected[i] / 8] |= 1U << (selected[i] % 8);
  }
  // The 32-byte result straddles an output page boundary.
  uchar *bits = output + PGSIZE - 16;
  check(pgaccess((void *)pages, 256, bits) == 0, "cross-page output");
  check(memcmp(bits, expected, 32) == 0, "boundary bit positions");
  check(pgaccess((void *)pages, 256, bits) == 0, "rescan");
  for (int i = 0; i < 32; i++)
    check(bits[i] == 0, "cleared bits must stay clear without access");
  pages[8 * PGSIZE]++;
  check(pgaccess((void *)(pages + 1), 9, bits) == 0, "unaligned scan");
  check(bits[0] == 0 && bits[1] == 1, "new access after clearing");
  for (int i = 0; i < 256; i++)
    pages[i * PGSIZE]++;
  check(pgaccess((void *)pages, 256, bits) == 0, "all 256 pages");
  for (int i = 0; i < 32; i++)
    check(bits[i] == 255, "all bits set");
  printf("pgtblextra: access rounds and bit boundaries OK\n");
}

static void
invalid_tests(void)
{
  check(pgaccess((void *)pages, 0, (void *)MAXVA) == 0, "zero-page query");
  check(pgaccess((void *)pages, -1, output) == -1, "negative count");
  check(pgaccess((void *)pages, 257, output) == -1, "count limit");
  check(pgaccess((void *)MAXVA, 1, output) == -1, "MAXVA scan");
  check(pgaccess((void *)~0UL, 1, output) == -1, "overflowing start");
  check(pgaccess((void *)(MAXVA - PGSIZE), 2, output) == -1,
        "range exceeds MAXVA");
  check(pgaccess((void *)TRAPFRAME, 1, output) == -1, "supervisor scan");
  check(pgaccess((void *)pages, 8, (void *)MAXVA) == -1, "invalid output");
  check(pgaccess((void *)pages, 256, (void *)(MAXVA - 1)) == -1,
        "output range exceeds MAXVA");
  check(pgaccess((void *)pages, 8, (void *)access_tests) == -1,
        "read-only text output");
  check(pgaccess((void *)pages, 8, (void *)USYSCALL) == -1,
        "read-only shared output");
  check(pgaccess((void *)access_tests, 1, output) == 0, "text scan");
  check(pgaccess((void *)USYSCALL, 1, output) == 0, "shared page scan");

  char *old = sbrk(0);
  char *lazy = sbrklazy(3 * PGSIZE);
  check(lazy != SBRK_ERROR, "lazy reservation");
  char *aligned = (char *)PGROUNDUP((uint64)lazy);
  check(pgaccess(aligned, 1, output) == -1, "unmapped scan");
  check((pgpte(aligned) & PTE_V) == 0, "scan must not allocate");
  check(pgaccess((void *)pages, 8, aligned) == -1, "unmapped output");
  check((pgpte(aligned) & PTE_V) == 0, "output must not allocate");

  aligned[0] = 1; // Materialize only the first page.
  check(pgaccess(aligned, 1, output) == 0, "clear materialized page");
  aligned[0]++;
  check(pgaccess(aligned, 2, output) == -1, "partially unmapped scan");
  check(pgaccess(aligned, 1, output) == 0 && output[0] == 1,
        "failed scan must preserve A");
  aligned[PGSIZE - 1] = 85;
  check(pgaccess((void *)pages, 9, aligned + PGSIZE - 1) == -1,
        "partially unmapped output");
  check((uchar)aligned[PGSIZE - 1] == 85,
        "failed output must not write prefix");
  check((pgpte(aligned + PGSIZE) & PTE_V) == 0,
        "failed cross-page output must not allocate");
  check(sbrk(-((uint64)sbrk(0) - (uint64)old)) != SBRK_ERROR,
        "release lazy reservation");
  printf("pgtblextra: invalid ranges, permissions and lazy holes OK\n");
}

static int
available_pages(void)
{
  int fds[2], count, status;
  check(pipe(fds) == 0, "memory probe pipe");
  int pid = fork();
  check(pid >= 0, "memory probe fork");
  if (pid == 0) {
    close(fds[0]);
    count = 0;
    while (sbrk(PGSIZE) != SBRK_ERROR)
      count++;
    // Repeated failures must clean up any partially allocated proc resources.
    for (int i = 0; i < 8; i++) {
      int child = fork();
      if (child == 0)
        exit(0);
      if (child > 0)
        wait(0);
    }
    write(fds[1], &count, sizeof(count));
    exit(0);
  }
  close(fds[1]);
  check(read(fds[0], &count, sizeof(count)) == sizeof(count),
        "memory probe read");
  close(fds[0]);
  check(wait(&status) == pid && status == 0, "memory probe wait");
  return count;
}

static void
shared_tests(void)
{
  int status;
  check(getpid() == ugetpid(), "current PID");
  int before = available_pages();
  for (int i = 0; i < 64; i++) {
    int pid = fork();
    check(pid >= 0, "fork/exec loop");
    if (pid == 0) {
      check(getpid() == ugetpid(), "child PID before exec");
      char *args[] = {"pgtblextra", "exec-child", 0};
      exec(args[0], args);
      exit(1);
    }
    check(wait(&status) == pid && status == 0, "child PID after exec");
  }
  int after = available_pages();
  printf("pgtblextra: allocatable pages before=%d after=%d\n", before, after);
  check(before == after, "fork/exec/wait must not leak pages");
  for (int mode = 0; mode < 2; mode++) {
    int pid = fork();
    check(pid >= 0, "protection test fork");
    if (pid == 0) {
      if (mode == 0)
        *(volatile int *)USYSCALL = -1;
      else
        ((void (*)(void))USYSCALL)();
      exit(99);
    }
    check(wait(&status) == pid && status == -1,
          "USYSCALL write/execute must terminate child");
  }
  printf("pgtblextra: shared page PID, exec, protection and lifetime OK\n");
}

int
main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "exec-child") == 0) {
    check(getpid() == ugetpid(), "exec PID");
    exit(0);
  }
  access_tests();
  invalid_tests();
  shared_tests();
  uint64 s, n;
  check(ksupernpte(&s, &n) == 0 && s >= 93 && n <= 1610,
        "kernel mapping counts");
  printf("pgtblextra: kernel superpage PTEs=%ld regular PTEs=%ld\n", s, n);
  printf("pgtblextra: ALL TESTS PASSED\n");
  exit(0);
}
