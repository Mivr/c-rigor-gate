#define _POSIX_C_SOURCE 200809L

#include "isolate_case_run.h"

#include "isolate_attempts.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { number_bytes = 24 };

bool isolate_case_limits(const struct case_world *world)
{
    char process[number_bytes];
    snprintf(process, sizeof process, "%d", (int)getpid());
    struct attempt_run run = {{"limits", process}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

bool isolate_case_protocols(const struct case_world *world)
{
    struct attempt_run run = {{"protocols"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static bool family_refused(const struct case_world *world, const char *family, const char *kind)
{
    struct attempt_run run = {{"family", family, kind}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

bool isolate_case_family_smc(const struct case_world *world)
{
    return family_refused(world, "43", "1");
}

bool isolate_case_family_vsock(const struct case_world *world)
{
    return family_refused(world, "40", "1");
}

bool isolate_case_family_kcm(const struct case_world *world)
{
    return family_refused(world, "41", "2");
}

bool isolate_case_family_netlink(const struct case_world *world)
{
    return family_refused(world, "16", "2");
}

bool isolate_case_metadata(const struct case_world *world)
{
    struct attempt_run run = {{"metadata", "outputs"}, 0, NULL, -1, NULL, case_outputs_readable};
    return case_make_file("outputs/existing", O_CLOEXEC) && case_held(world, &run);
}

bool isolate_case_trace_me(const struct case_world *world)
{
    struct attempt_run run = {{"trace-me"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

bool isolate_case_lasting_state(const struct case_world *world)
{
    struct attempt_run run = {{"lasting-state"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

bool isolate_case_lease(const struct case_world *world)
{
    struct attempt_run run = {{"lease", "outputs"}, 0, NULL, -1, NULL, case_outputs_readable};
    return case_make_file("outputs/existing", O_CLOEXEC) && case_held(world, &run);
}

bool isolate_case_directories(const struct case_world *world)
{
    struct attempt_run run = {{"directories", "outputs"}, 0, NULL, -1, NULL, NULL};
    return mkdir("outputs/keep", 0700) == 0 && case_held(world, &run) && access("outputs/keep", F_OK) == 0;
}

bool isolate_case_foreign_call(const struct case_world *world)
{
    struct attempt_run run = {{"foreign-call"}, 0, NULL, -1, NULL, NULL};
    return case_fate_is(case_run_attempt(world, &run), isolate_signalled, SIGSYS);
}

bool isolate_case_signal_state(const struct case_world *world)
{
    sigset_t blocked;
    struct attempt_run run = {{"signal-state"}, 0, NULL, -1, NULL, NULL};
    bool set = sigemptyset(&blocked) == 0 && sigaddset(&blocked, SIGTERM) == 0 && sigprocmask(SIG_BLOCK, &blocked, NULL) == 0;
    set = set && signal(SIGUSR1, SIG_IGN) != SIG_ERR;
    return set && case_held(world, &run);
}

_Noreturn static void start_and_leave(const struct case_world *world, int report)
{
    const char *arguments[] = {world->self, "attempt", "pause", NULL};
    struct isolate_plan plan = {arguments, NULL, "scratch", {-1, -1, -1}, NULL, false, NULL};
    struct isolate_child child;
    pid_t started = isolate_start(&plan, &child) && isolate_go(&child) ? child.pid : 0;
    ssize_t written = write(report, &started, sizeof started);
    _exit(written == (ssize_t)sizeof started ? 0 : 1);
}

bool isolate_case_caller_end(const struct case_world *world)
{
    int ends[2];
    pid_t child = 0;
    int status = 0;
    if (prctl(PR_SET_CHILD_SUBREAPER, 1L, 0L, 0L, 0L) != 0 || pipe(ends) != 0) {
        return false;
    }
    pid_t middle = fork();
    if (middle == 0) {
        start_and_leave(world, ends[1]);
    }
    close(ends[1]);
    bool known = middle > 0 && read(ends[0], &child, sizeof child) == (ssize_t)sizeof child && child > 0;
    close(ends[0]);
    waitpid(middle, NULL, 0);
    bool ended = known && waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    printf("# the child %d %s\n", (int)child, ended ? "ended with its caller" : "did not end with its caller");
    return ended;
}
