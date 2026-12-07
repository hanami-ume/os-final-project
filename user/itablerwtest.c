// Concurrent itable.lock (RWSpinlock) stress test:
// readers repeatedly open/fstat/close shared files while writers create and
// unlink files in parallel. Verifies no deadlock, no inode leak, and valid
// stat metadata.
#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

static void
check(int ok, char *msg)
{
  if (!ok) {
    printf("itablerwtest: FAIL: %s\n", msg);
    exit(1);
  }
}

static void
reader_worker(int rounds)
{
  struct stat st;

  for (int i = 0; i < rounds; i++) {
    int fd = open("README", O_RDONLY);
    check(fd >= 0, "reader open README");
    check(fstat(fd, &st) == 0 && st.type == T_FILE && st.size > 0,
          "reader fstat README");
    close(fd);
    if (stat("README", &st) != 0 || st.size == 0)
      check(0, "reader stat README");
  }
  exit(0);
}

static void
writer_worker(int id, int rounds)
{
  char name[16];
  struct stat st;

  name[0] = 'r';
  name[1] = 'w';
  name[2] = '0' + id;
  name[3] = '_';
  name[5] = '\0';

  for (int i = 0; i < rounds; i++) {
    name[4] = 'a' + (i % 8);
    int fd = open(name, O_CREATE | O_RDWR);
    check(fd >= 0, "writer create");
    check(write(fd, name, 5) == 5, "writer write");
    check(fstat(fd, &st) == 0 && st.size == 5, "writer fstat");
    close(fd);
    check(unlink(name) == 0, "writer unlink");
  }
  exit(0);
}

int
main(void)
{
  enum { NREADERS = 4, NWRITERS = 2, R_ROUNDS = 200, W_ROUNDS = 40 };
  int pids[NREADERS + NWRITERS];

  for (int i = 0; i < NREADERS; i++) {
    pids[i] = fork();
    check(pids[i] >= 0, "fork reader");
    if (pids[i] == 0)
      reader_worker(R_ROUNDS);
  }
  for (int i = 0; i < NWRITERS; i++) {
    pids[NREADERS + i] = fork();
    check(pids[NREADERS + i] >= 0, "fork writer");
    if (pids[NREADERS + i] == 0)
      writer_worker(i, W_ROUNDS);
  }

  for (int i = 0; i < NREADERS + NWRITERS; i++) {
    int st = -1;
    check(wait(&st) > 0 && st == 0, "worker exit status");
  }

  // Ensure NINODE slots were not leaked across concurrent iget/iput cycles.
  for (int i = 0; i < 60; i++) {
    int fd = open("README", O_RDONLY);
    check(fd >= 0, "post-test open README");
    close(fd);
  }

  printf("itablerwtest: OK\n");
  exit(0);
}
