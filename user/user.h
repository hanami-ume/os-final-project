#define SBRK_ERROR ((char *)-1)

struct stat;
struct sysinfo;

// system calls
int fork(void);
int exit(int) __attribute__((noreturn));
int wait(int *);
int pipe(int *);
int write(int, const void *, int);
int read(int, void *, int);
int close(int);
int kill(int);
int exec(const char *, char **);
int open(const char *, int);
int mknod(const char *, short, short);
int unlink(const char *);
int fstat(int fd, struct stat *);
int link(const char *, const char *);
int mkdir(const char *);
int chdir(const char *);
int dup(int);
int getpid(void);
char *sys_sbrk(int, int);
int pause(int);
int uptime(void);

// scheduler framework (kernel/schedinfo.h)
struct pinfo;
struct cpustat;
struct sched_params;
struct sched_event;
int getpinfo(int pid, struct pinfo *, int n);
int getschedstat(struct cpustat *, int n);
int getschedparams(struct sched_params *);
int schedtrace(struct sched_event *, int n);
int schedtrace_ctl(int cmd);
int setpriority(int pid, int prio);
int getpriority(int pid);
int sync(void);
int trace(uint64);
int sysinfo(struct sysinfo *);
int interpose(uint64, const char *);
int sigalarm(int, void (*handler)());
int sigreturn(void);
int vmprint(void);
int pgaccess(void *base, int len, void *mask);
uint64 pgpte(void *);
int ksupernpte(uint64 *, uint64 *);
int cpupin(int);
int rwlktest(int);
int symlink(const char *, const char *);
int kbacktrace(int);

// ulib.c
int stat(const char *, struct stat *);
char *strcpy(char *, const char *);
void *memmove(void *, const void *, int);
char *strchr(const char *, char c);
int strcmp(const char *, const char *);
char *gets(char *, int max);
uint strlen(const char *);
void *memset(void *, int, uint);
int atoi(const char *);
int parsemask(const char *, uint64 *);
int memcmp(const void *, const void *, uint);
void *memcpy(void *, const void *, uint);
char *sbrk(int);
char *sbrklazy(int);
int ugetpid(void);
int statistics(void *, int);

// printf.c
void fprintf(int, const char *, ...) __attribute__((format(printf, 2, 3)));
void printf(const char *, ...) __attribute__((format(printf, 1, 2)));

// umalloc.c
void *malloc(uint);
void free(void *);
