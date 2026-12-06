#define _POSIX_C_SOURCE 200809L

#include "isolate_case_run.h"

#include <errno.h>
#include <linux/seccomp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { number_offset = 0, notice_bytes = 256, spin_text_bytes = 24, notice_runs = 20, run_limit_ms = 5000, short_spin_ms = 30 };

struct watch_count {
    int listener;
    unsigned calls;
    unsigned answered;
};

static struct sock_filter exit_rules[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, number_offset),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};

static const struct sock_fprog exit_notice = {.len = sizeof exit_rules / sizeof exit_rules[0], .filter = exit_rules};

static _Alignas(16) unsigned char notice_space[notice_bytes];

static bool count_call(void *context, pid_t child)
{
    struct watch_count *count = context;
    (void)child;
    count->calls++;
    return true;
}

static bool answer_notice(void *context, pid_t child)
{
    struct watch_count *count = context;
    struct seccomp_notif *notice = (struct seccomp_notif *)(void *)notice_space;
    (void)child;
    count->calls++;
    memset(notice_space, 0, sizeof notice_space);
    if (ioctl(count->listener, SECCOMP_IOCTL_NOTIF_RECV, notice) != 0) {
        return errno == ENOENT || errno == EINTR;
    }
    struct seccomp_notif_resp answer = {0, 0, 0, SECCOMP_USER_NOTIF_FLAG_CONTINUE};
    memcpy(&answer, notice, sizeof(uint64_t));
    count->answered += ioctl(count->listener, SECCOMP_IOCTL_NOTIF_SEND, &answer) == 0;
    return true;
}

static struct isolate_fate watched_run(const struct case_world *world, const struct sock_fprog *filter, struct isolate_watch *watch, int hung_up)
{
    char spin[spin_text_bytes];
    snprintf(spin, sizeof spin, "%d", short_spin_ms);
    const char *arguments[] = {world->self, "attempt", "spin", spin, "0", NULL};
    struct isolate_plan plan = {arguments, NULL, "scratch", {-1, -1, -1}, filter, false, NULL};
    struct isolate_child child;
    struct isolate_fate fate;
    memset(&fate, 0, sizeof fate);
    fate.kind = isolate_failed;
    if (isolate_start(&plan, &child) && isolate_go(&child)) {
        struct watch_count *count = watch->context;
        count->listener = child.listener;
        watch->descriptor = hung_up >= 0 ? hung_up : child.listener;
        fate = isolate_finish(&child, run_limit_ms, watch);
    }
    return fate;
}

bool isolate_case_watch_hang_up(const struct case_world *world)
{
    int ends[2];
    if (pipe(ends) != 0) {
        return false;
    }
    close(ends[1]);
    struct watch_count count = {-1, 0, 0};
    struct isolate_watch watch = {ends[0], count_call, &count};
    struct isolate_fate fate = watched_run(world, NULL, &watch, ends[0]);
    close(ends[0]);
    printf("# ready was called %u times for a descriptor that only hung up\n", count.calls);
    return case_fate_is(fate, isolate_exited, 0) && count.calls == 0;
}

bool isolate_case_watch_notices(const struct case_world *world)
{
    unsigned exited = 0;
    unsigned answered = 0;
    for (unsigned run = 0; run < notice_runs; run++) {
        struct watch_count count = {-1, 0, 0};
        struct isolate_watch watch = {-1, answer_notice, &count};
        struct isolate_fate fate = watched_run(world, &exit_notice, &watch, -1);
        exited += fate.kind == isolate_exited && fate.code == 0;
        answered += count.answered;
    }
    printf("# %u of %u runs exited, %u exit notices answered\n", exited, (unsigned)notice_runs, answered);
    return exited == notice_runs && answered >= notice_runs;
}
