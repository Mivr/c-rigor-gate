#ifndef RIGOR_ISOLATE_H
#define RIGOR_ISOLATE_H

#include <linux/filter.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/types.h>

enum { isolate_child_fd_count = 3 };

struct isolate_plan {
    const char *const *arguments;
    char *const *environment;
    const char *scratch;
    int child_fds[isolate_child_fd_count];
    const struct sock_fprog *filter;
    bool fixed_layout;
    const char *const *readable;
};

struct isolate_child {
    pid_t pid;
    int channel;
    int pidfd;
    int listener;
    int error;
};

enum isolate_kind { isolate_exited, isolate_signalled, isolate_timed_out, isolate_failed };

struct isolate_fate {
    enum isolate_kind kind;
    int code;
    struct rusage usage;
};

struct isolate_watch {
    int descriptor;
    bool (*ready)(void *context, pid_t child);
    void *context;
};

bool isolate_start(const struct isolate_plan *plan, struct isolate_child *child);
bool isolate_go(struct isolate_child *child);
struct isolate_fate isolate_finish(struct isolate_child *child, long time_limit_ms, const struct isolate_watch *watch);
void isolate_report_unavailable(FILE *stream, int error);
long isolate_tree_cpu_ms(pid_t session);

#endif
