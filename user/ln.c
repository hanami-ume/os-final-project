#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  int soft;
  char *old, *new;

  if (argc == 4 && strcmp(argv[1], "-s") == 0) {
    soft = 1;
    old = argv[2];
    new = argv[3];
  } else if (argc == 3) {
    soft = 0;
    old = argv[1];
    new = argv[2];
  } else {
    fprintf(2, "Usage: ln [-s] old new\n");
    exit(1);
  }

  if (soft) {
    if (symlink(old, new) < 0) {
      fprintf(2, "symlink %s %s: failed\n", old, new);
      exit(1);
    }
  } else {
    if (link(argv[1], argv[2]) < 0) {
      fprintf(2, "link %s %s: failed\n", argv[1], argv[2]);
      exit(1);
    }
  }
  exit(0);
}
