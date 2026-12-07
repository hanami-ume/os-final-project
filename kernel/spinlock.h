// Mutual exclusion lock.
struct spinlock {
  uint locked; // Is the lock held?

  // For debugging and lock-contention stats:
  char *name;      // Name of lock.
  struct cpu *cpu; // The cpu holding the lock.
  int nts;         // Number of failed test-and-set spins.
  int n;           // Number of acquire attempts.
};
