#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/sysinfo.h"
#include "user/user.h"

int
main(void)
{
  struct sysinfo before, during, after;
  int pid;

  if (sysinfo(&before) < 0) {
    printf("failed\n");
    exit(1);
  }

  if (sbrk(PGSIZE) == SBRK_ERROR || sysinfo(&during) < 0) {
    printf("allocation test failed\n");
    exit(1);
  }
  if (during.freemem > before.freemem - PGSIZE) {
    printf("freemem did not decrease\n");
    exit(1);
  }
  sbrk(-PGSIZE);

  pid = fork();
  if (pid < 0) {
    printf("fork failed\n");
    exit(1);
  }
  if (pid == 0) {
    if (sysinfo(&after) < 0 || after.nproc < before.nproc + 1) {
      printf("nproc did not increase\n");
      exit(1);
    }
    exit(0);
  }
  if (wait(0) < 0 || sysinfo(&after) < 0) {
    printf("final sysinfo failed\n");
    exit(1);
  }

  printf("OK (freemem=%ld, nproc=%ld)\n", after.freemem, after.nproc);
  exit(0);
}
