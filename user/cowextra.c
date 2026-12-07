// Focused COW regressions beyond cowtest's single-page copyout coverage.
#include "kernel/types.h"
#include "kernel/riscv.h"
#include "user/user.h"

static void
check(int ok, char *message)
{
  if (!ok) {
    printf("cowextra: FAIL %s\n", message);
    exit(1);
  }
}

static void
joined(int pid, int expected)
{
  int status = 123;
  check(pid > 0 && wait(&status) == pid && status == expected, "child status");
}

static void
crosscopy(void)
{
  uint64 top = (uint64)sbrk(0);
  if (top % PGSIZE)
    check(sbrk(PGSIZE - top % PGSIZE) != SBRK_ERROR, "align");
  char *p = sbrklazy(3 * PGSIZE);
  check(p != SBRK_ERROR, "lazy allocation");
  memset(p, 'P', 2 * PGSIZE);
  int fd[2];
  check(pipe(fd) == 0, "pipe");
  int pid = fork();
  check(pid >= 0, "fork");
  if (pid == 0) {
    char input[32];
    memset(input, 'C', sizeof(input));
    p[PGSIZE] = 'C';
    check(write(fd[1], input, sizeof(input)) == sizeof(input), "pipe write");
    check(read(fd[0], p + PGSIZE - 16, sizeof(input)) == sizeof(input),
          "COW/writable copyout");
    check(memcmp(p + PGSIZE - 16, input, sizeof(input)) == 0, "copied bytes");
    check(write(fd[1], input, sizeof(input)) == sizeof(input), "pipe write 2");
    check(read(fd[0], p + 2 * PGSIZE - 16, sizeof(input)) == sizeof(input),
          "writable/lazy copyout");
    check(memcmp(p + 2 * PGSIZE - 16, input, sizeof(input)) == 0,
          "lazy copied bytes");
    exit(0);
  }
  joined(pid, 0);
  for (int i = 0; i < 2 * PGSIZE; ++i)
    check(p[i] == 'P', "parent isolation");
  for (int i = 2 * PGSIZE; i < 3 * PGSIZE; ++i)
    check(p[i] == 0, "parent lazy zero page");
  p[0] = 'R';
  check(p[0] == 'R', "write after child exit");
  pid = fork();
  check(pid >= 0, "exec fork");
  if (pid == 0) {
    char *argv[] = {"echo", "cowextra: exec child", 0};
    exec("echo", argv);
    exit(1);
  }
  joined(pid, 0);
  check(p[0] == 'R', "parent data after exec");
  p[0] = 'E';
  check(p[0] == 'E', "write after child exec");
  close(fd[0]);
  close(fd[1]);
  check(sbrk(-3 * PGSIZE) != SBRK_ERROR, "shrink");
  printf("cowextra: cross-page copyout, lazy isolation, exit/exec: ok\n");
}

int
main(void)
{
  crosscopy();
  int fd[2];
  check(pipe(fd) == 0, "readonly pipe");
  check(write(fd[1], "x", 1) == 1, "readonly pipe write");
  check(read(fd[0], (void *)main, 1) == -1, "copyout must reject text");
  close(fd[0]);
  close(fd[1]);
  int pid = fork();
  check(pid >= 0, "readonly fork");
  if (pid == 0) {
    *(volatile char *)main = 0;
    exit(42);
  }
  joined(pid, -1);
  printf("cowextra: readonly user store and copyout: ok\n");
  printf("ALL COW EXTRA TESTS PASSED\n");
  exit(0);
}
