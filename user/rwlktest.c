#include "kernel/types.h"
#include "user/user.h"

int
main(void)
{
  int ncpu = 4;

  // reset barrier (returns -1 if fewer than 4 CPUs are online)
  if (rwlktest(1) < 0) {
    printf("rwlktest: requires CPUS=4\n");
    exit(1);
  }

  for (int i = 0; i < ncpu; i++) {
    if (fork() == 0) {
      int r = rwlktest(0);
      exit(r);
    }
  }

  int passed = 0;
  for (int i = 0; i < ncpu; i++) {
    int status;
    wait(&status);
    if (status == 0)
      passed++;
  }

  printf("rwlktest: %d/%d CPUs succeeded\n", passed, ncpu);
  exit(passed == ncpu ? 0 : 1);
}
