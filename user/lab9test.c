#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/param.h"
#include "kernel/fs.h"
#include "user/user.h"

static void
check(int ok, char *message)
{
  if (!ok) {
    printf("lab9test: FAIL: %s\n", message);
    exit(1);
  }
}

static void
content(char *path)
{
  char c;
  int fd = open(path, O_RDONLY);
  check(fd >= 0, "open target");
  check(read(fd, &c, 1) == 1 && c == 'x', "read target");
  close(fd);
}

static void
paths(void)
{
  int fd;
  char deep[MAXPATH];
  struct stat st;

  check(mkdir("lab9tmp") == 0 && chdir("lab9tmp") == 0, "test directory");
  fd = open("abcdefghijklmn", O_CREATE | O_RDWR);
  check(fd >= 0, "14-byte filename");
  check(write(fd, "x", 1) == 1, "write target");
  close(fd);
  content("abcdefghijklmn");
  content("abcdefghijklmn-extra");
  check(mkdir("sub") == 0, "relative link directory");
  check(symlink("../abcdefghijklmn", "sub/rel") == 0, "relative target");
  content("/lab9tmp/sub/rel");
  check(symlink("sub/rel", "chain") == 0, "link chain");
  content("chain");
  fd = open("chain", O_CREATE | O_RDWR);
  check(fd >= 0, "O_CREATE follows existing target");
  close(fd);

  check(link("chain", "hard") == 0, "hard link to symlink");
  fd = open("hard", O_RDONLY | O_NOFOLLOW);
  check(fd >= 0 && fstat(fd, &st) == 0 && st.type == T_SYMLINK &&
            st.nlink == 2,
        "O_NOFOLLOW and hard-link inode");
  close(fd);
  check(unlink("chain") == 0, "unlink link only");
  content("hard");
  check(unlink("hard") == 0, "unlink hard link");

  check(symlink("missing", "dangling") == 0, "dangling link creation");
  check(open("dangling", O_RDONLY) < 0, "dangling link open");
  check(symlink("self", "self") == 0, "self link creation");
  check(open("self", O_RDONLY) < 0, "self cycle limit");
  check(symlink("", "empty") < 0, "empty target rejected");
  check(symlink("missing", "") < 0, "empty link path rejected");
  check(symlink("missing", "/") < 0, "root link path rejected");
  check(open("abcdefghijklmn/child", O_CREATE | O_RDWR) < 0,
        "regular file cannot be a parent");

  memset(deep, '/', MAXPATH - 1);
  for (int i = 0; i < 56; i++) {
    deep[2 * i] = '.';
    deep[2 * i + 1] = '/';
  }
  strcpy(deep + 112, "abcdefghijklmn/");
  content(deep);

  check(symlink(".", "s") == 0, "directory link");
  for (int i = 0; i < 11; i++) {
    deep[2 * i] = 's';
    deep[2 * i + 1] = '/';
  }
  strcpy(deep + 20, "abcdefghijklmn");
  content(deep);
  strcpy(deep + 20, "s/abcdefghijklmn");
  check(open(deep, O_RDONLY) < 0, "global expansion limit");
  check(open(deep, O_RDONLY | O_NOFOLLOW) < 0,
        "O_NOFOLLOW still limits intermediate links");

  check(symlink("sub", "dirlink") == 0, "directory alias");
  fd = open("dirlink/new", O_CREATE | O_RDWR);
  check(fd >= 0, "create through directory link");
  close(fd);
  check(unlink("sub/new") == 0, "remove created file");
  check(symlink("../abcdefghijklmn", "dirlink/created") == 0,
        "create symlink through directory link");
  content("sub/created");

  check(unlink("sub/created") == 0 && unlink("dirlink") == 0 &&
            unlink("s") == 0 && unlink("self") == 0 &&
            unlink("dangling") == 0 && unlink("sub/rel") == 0 &&
            unlink("sub") == 0 && unlink("abcdefghijklmn") == 0,
        "path cleanup");
  check(chdir("/") == 0 && unlink("lab9tmp") == 0, "directory cleanup");
  printf("lab9test: paths ok\n");
}

static void
truncatefile(void)
{
  static char block[BSIZE];
  int count = NDIRECT + 2 * NINDIRECT + 1;
  struct stat st;

  for (int round = 0; round < 3; round++) {
    int fd = open("lab9large", O_CREATE | O_RDWR | O_TRUNC);
    check(fd >= 0 && fstat(fd, &st) == 0 && st.size == 0, "truncate size");
    for (int i = 0; i < count; i++) {
      *(int *)block = i + round;
      check(write(fd, block, BSIZE) == BSIZE, "write double indirect");
    }
    close(fd);
    fd = open("lab9large", O_RDONLY);
    check(fd >= 0, "reopen large file");
    for (int i = 0; i < count; i++)
      check(read(fd, block, BSIZE) == BSIZE && *(int *)block == i + round,
            "read double indirect");
    check(read(fd, block, 1) == 0, "large file EOF");
    close(fd);
  }
  check(unlink("lab9large") == 0, "unlink large file");
  printf("lab9test: truncate ok\n");
}

int
main(void)
{
  paths();
  truncatefile();
  printf("lab9test: ALL TESTS PASSED\n");
  exit(0);
}
