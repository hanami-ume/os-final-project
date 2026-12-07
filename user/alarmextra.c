// Additional behavioral tests for sigalarm/sigreturn.
#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

volatile static int calls;
volatile static int other_calls;

static void
fail(char *why)
{
  printf("alarmextra FAIL: %s\n", why);
  exit(1);
}

static void
burn(int ticks)
{
  uint start = uptime();
  while (uptime() - start < ticks)
    asm volatile("nop");
}

static void
waitcalls(int target)
{
  uint start = uptime();
  while (calls < target && uptime() - start < 40)
    asm volatile("nop");
  if (calls < target)
    fail("callback timeout");
}

static void
handler(void)
{
  calls++;
  sigreturn();
  fail("sigreturn returned to handler");
}

static void
other_handler(void)
{
  other_calls++;
  sigalarm(0, 0);
  sigreturn();
  fail("other sigreturn returned");
}

// fork while a backup is active: only the parent may restore that backup.
static void
fork_handler(void)
{
  int pid = fork();
  if (pid < 0)
    fail("fork in handler");
  if (pid == 0) {
    if (sigreturn() != -1)
      fail("child inherited active backup");
    burn(3);
    exit(0);
  }
  int status;
  if (wait(&status) != pid || status != 0)
    fail("child alarm reset");
  calls++;
  sigalarm(0, 0);
  sigreturn();
  fail("fork handler returned");
}

static void
exec_handler(void)
{
  char *argv[] = {"alarmextra", "afterexec", 0};
  exec("alarmextra", argv);
  fail("exec in handler");
}

int
main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "afterexec") == 0) {
    if (sigreturn() != -1)
      fail("exec retained active backup");
    burn(4);
    printf("alarmextra exec reset OK\n");
    exit(0);
  }

  if (sigreturn() != -1 || sigalarm(-1, handler) != -1)
    fail("invalid request handling");
  unsigned int i = 0x00646c72;
  if (strcmp((char *)&i, "rld") != 0)
    fail("unexpected endianness");
  printf("assembly example: H%x Wo%s\n", 57616, (char *)&i);

  sigalarm(1, handler);
  waitcalls(2);
  sigalarm(0, 0);
  int saved = calls;
  burn(4);
  if (calls != saved)
    fail("delivery after disable");
  sigalarm(2, handler);
  waitcalls(saved + 2);
  sigalarm(1, other_handler);
  uint start = uptime();
  while (!other_calls && uptime() - start < 40)
    asm volatile("nop");
  if (other_calls != 1)
    fail("replace handler");
  saved = calls;
  burn(3);
  if (calls != saved || other_calls != 1)
    fail("handler disable did not persist");
  printf("alarmextra disable/rearm/replace OK\n");

  for (int n = 1; n <= 2; n++) {
    int pid = fork();
    if (pid < 0)
      fail("concurrent fork");
    if (pid == 0) {
      calls = 0;
      sigalarm(n, handler);
      waitcalls(3);
      sigalarm(0, 0);
      exit(0);
    }
  }
  for (int n = 0; n < 2; n++) {
    int status;
    if (wait(&status) < 0 || status != 0)
      fail("independent process alarms");
  }
  if (calls != saved)
    fail("child modified parent state");
  printf("alarmextra independent processes OK\n");

  saved = calls;
  sigalarm(1, fork_handler);
  waitcalls(saved + 1);
  printf("alarmextra fork during handler OK\n");

  for (int n = 0; n < 8; n++) {
    int pid = fork();
    if (pid < 0)
      fail("slot reuse fork");
    if (pid == 0) {
      if (sigreturn() != -1)
        fail("stale backup in reused slot");
      burn(2);
      sigalarm(1, handler);
      exit(0);
    }
    int status;
    if (wait(&status) != pid || status != 0)
      fail("slot reuse child");
  }
  printf("alarmextra slot reuse OK\n");

  int pid = fork();
  if (pid < 0)
    fail("exec child fork");
  if (pid == 0) {
    sigalarm(1, exec_handler);
    burn(40);
    fail("exec handler timeout");
  }
  int status;
  if (wait(&status) != pid || status != 0)
    fail("exec child");
  printf("alarmextra ALL PASSED\n");
  exit(0);
}
