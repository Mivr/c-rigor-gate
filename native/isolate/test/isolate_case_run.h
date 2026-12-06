#ifndef RIGOR_ISOLATE_CASE_RUN_H
#define RIGOR_ISOLATE_CASE_RUN_H

#include "isolate.h"
#include "isolate_cases.h"

enum { case_word_capacity = 4 };

struct attempt_run {
    const char *words[case_word_capacity];
    long limit_ms;
    const struct sock_fprog *filter;
    int status_fd;
    char *const *environment;
    const char *const *readable;
};

struct isolate_fate case_run_attempt(const struct case_world *world, const struct attempt_run *run);
bool case_fate_is(struct isolate_fate fate, enum isolate_kind kind, int code);
bool case_held(const struct case_world *world, const struct attempt_run *run);
bool case_make_file(const char *path, int flags);
bool isolate_case_limits(const struct case_world *world);
bool isolate_case_protocols(const struct case_world *world);
bool isolate_case_family_smc(const struct case_world *world);
bool isolate_case_family_vsock(const struct case_world *world);
bool isolate_case_family_kcm(const struct case_world *world);
bool isolate_case_family_netlink(const struct case_world *world);
bool isolate_case_metadata(const struct case_world *world);
bool isolate_case_trace_me(const struct case_world *world);
bool isolate_case_lasting_state(const struct case_world *world);
bool isolate_case_lease(const struct case_world *world);
bool isolate_case_directories(const struct case_world *world);
bool isolate_case_foreign_call(const struct case_world *world);
bool isolate_case_signal_state(const struct case_world *world);
bool isolate_case_caller_end(const struct case_world *world);
bool isolate_case_watch_hang_up(const struct case_world *world);
bool isolate_case_watch_notices(const struct case_world *world);
bool isolate_case_reads_outside(const struct case_world *world);
bool isolate_case_reads_declared(const struct case_world *world);
bool isolate_case_proc_in_fork(const struct case_world *world);
bool isolate_case_temporary(const struct case_world *world);
bool isolate_case_missing_input(const struct case_world *world);

extern const char *const case_outputs_readable[];

#endif
