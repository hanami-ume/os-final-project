// System call numbers
#define SYS_fork   1
#define SYS_exit   2
#define SYS_wait   3
#define SYS_pipe   4
#define SYS_read   5
#define SYS_kill   6
#define SYS_exec   7
#define SYS_fstat  8
#define SYS_chdir  9
#define SYS_dup    10
#define SYS_getpid 11
#define SYS_sbrk   12
#define SYS_pause  13
#define SYS_uptime 14
#define SYS_open   15
#define SYS_write  16
#define SYS_mknod  17
#define SYS_unlink 18
#define SYS_link   19
#define SYS_mkdir  20
#define SYS_close  21
#define SYS_sync   22

// scheduler framework (sched_core.c)
#define SYS_getpinfo       23
#define SYS_getschedstat   24
#define SYS_getschedparams 25
#define SYS_schedtrace     26
#define SYS_schedtrace_ctl 27
#define SYS_setpriority    28
#define SYS_getpriority    29

// syscall lab (trace, sysinfo, sandbox)
#define SYS_trace     30
#define SYS_sysinfo   31
#define SYS_interpose 32

// traps lab (alarm)
#define SYS_sigalarm  33
#define SYS_sigreturn 34

// pgtbl lab (vmprint, pgaccess, test helpers)
#define SYS_vmprint    35
#define SYS_pgaccess   36
#define SYS_pgpte      37
#define SYS_ksupernpte 38

// lock lab
#define SYS_cpupin   39
#define SYS_rwlktest 40

// fs lab (symlink)
#define SYS_symlink 41

// traps lab (backtrace demo for bttest)
#define SYS_kbacktrace 42
