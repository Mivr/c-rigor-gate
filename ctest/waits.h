/* How long a test waited for a CPU, so that the runner's time limits measure the test and not the load on the
 * worker (docs/ctest.md "Time limits", #563). Linux keeps, per thread, the time it was runnable but not running
 * (run_delay, the second field of /proc/<pid>/task/<tid>/schedstat). */
#ifndef CTEST_WAITS_H
#define CTEST_WAITS_H

#include <stdint.h>
#include <sys/types.h>

/* 1 when this kernel reports the wait of a thread. */
int ctest_waits_available(void);

/* The longest wait for a CPU of any live thread of pid, in ms; -1 when it cannot be read (the process is gone). */
int64_t ctest_waited_ms(pid_t pid);

/* Over every process of group pgid: the longest wait of any of its threads, and the processor time of the processes
 * with that of the children they reaped, both in ms. 0 = filled in, -1 = /proc cannot be read. */
int ctest_group_usage(pid_t pgid, int64_t *waited_ms, int64_t *cpu_ms);

#endif
