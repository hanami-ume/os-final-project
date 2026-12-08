#include "kernel/param.h"
#include "kernel/types.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  char *nargv[MAXARG];
  int i;

  if (argc < 3) {
    fprintf(2, "Usage: trace mask command [args...]\n");
    exit(1);
  }

  // 64-bit mask: system calls 32..42 (sandbox, alarm, symlink, ...) are
  // traceable too, e.g. "trace 0x20000000000 symlinktest" traces symlink.
  uint64 mask;
  if (parsemask(argv[1], &mask) < 0) {
    fprintf(2, "trace: bad mask %s\n", argv[1]);
    exit(1);
  }
  if (trace(mask) < 0) {
    fprintf(2, "trace: trace failed\n");
    exit(1);
  }

  for (i = 2; i < argc && i - 2 < MAXARG - 1; i++)
    nargv[i - 2] = argv[i];
  nargv[i - 2] = 0;

  exec(nargv[0], nargv);
  fprintf(2, "trace: exec %s failed\n", nargv[0]);
  exit(1);
}
