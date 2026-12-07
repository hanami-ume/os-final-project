#ifndef _SYSINFO_H_
#define _SYSINFO_H_

struct sysinfo {
  uint64 freemem; // available physical memory in bytes
  uint64 nproc;   // number of active (non-UNUSED) processes
};

#endif
