// Mutual exclusion lock.
struct spinlock {
  uint locked; // Is the lock held?

  // For debugging and lock-contention stats:
  char *name;      // Name of lock.
  struct cpu *cpu; // The cpu holding the lock.
  int nts;         // Number of failed test-and-set spins.
  int n;           // Number of acquire attempts.
};

// Writer-preferring reader-writer spinlock (lab7).
// When writers > 0, new readers back off so waiting writers cannot starve.
struct rwspinlock {
  uint readers; // Active readers currently in critical section.
  uint writers; // Waiting or active writers; blocks new readers.
  uint writer;  // 1 when a writer holds exclusive ownership.
};
