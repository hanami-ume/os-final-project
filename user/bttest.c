// bttest: backtrace (traps lab, OS Lab 10 task 1).
//
//   bttest          print the kernel backtrace of a system call; OK if it
//                   has at least 3 frames (sys_kbacktrace, syscall, usertrap)
//   bttest panic    panic the kernel on purpose to show the backtrace that
//                   panic() prints; needs a kernel built with PANICTEST=1
//
// Turn the addresses into source lines on the host with
//   riscv64-linux-gnu-addr2line -e kernel/kernel <addresses>

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  if (argc > 1 && strcmp(argv[1], "panic") == 0) {
    kbacktrace(1); // does not return if PANICTEST=1
    printf("bttest: panic test disabled; rebuild with make PANICTEST=1\n");
    exit(1);
  }

  pause(1); // as in the MIT test: go through the timer/sleep path once
  int n = kbacktrace(0);
  if (n >= 3) {
    printf("test bttest: OK (%d frames)\n", n);
    exit(0);
  }
  printf("test bttest: FAIL only %d frames\n", n);
  exit(1);
}
