#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "file_io.h"
#include "sha256.h"

#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

enum { path_bytes = 64, line_bytes = 128, nanoseconds_per_millisecond = 1000000, milliseconds = 1000, tick_seconds = 1, tree_factor = 2 };

struct own_clock {
    int timer;
    long started_ms;
    long limit_ms;
    long own_ms;
    bool over;
};

static char schedstat_line[line_bytes];

static long clock_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

static long thread_waited_ms(pid_t child, const char *thread)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "/proc/%d/task/%.16s/schedstat", (int)child, thread);
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t count = descriptor >= 0 ? read(descriptor, schedstat_line, sizeof schedstat_line - 1) : -1;
    if (descriptor >= 0) {
        close(descriptor);
    }
    if (count <= 0) {
        return 0;
    }
    schedstat_line[count] = '\0';
    const char *space = strchr(schedstat_line, ' ');
    return space != NULL ? (long)(strtoull(space + 1, NULL, 10) / nanoseconds_per_millisecond) : 0;
}

long fuzz_longest_wait_ms(pid_t child)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "/proc/%d/task", (int)child);
    DIR *tasks = opendir(path);
    long longest = 0;
    struct dirent *entry = NULL;
    while (tasks != NULL && (entry = readdir(tasks)) != NULL) {
        long waited = entry->d_name[0] != '.' ? thread_waited_ms(child, entry->d_name) : 0;
        longest = waited > longest ? waited : longest;
    }
    if (tasks != NULL) {
        closedir(tasks);
    }
    return longest;
}

static bool own_tick(void *context, pid_t child)
{
    struct own_clock *clock = context;
    uint64_t expirations = 0;
    if (read(clock->timer, &expirations, sizeof expirations) < 0) {
        return true;
    }
    long waited_own = clock_ms() - clock->started_ms - fuzz_longest_wait_ms(child);
    long tree_own = isolate_tree_cpu_ms(child) / tree_factor;
    clock->own_ms = waited_own > tree_own ? waited_own : tree_own;
    if (clock->own_ms >= clock->limit_ms && !clock->over) {
        clock->over = true;
        kill(child, SIGKILL);
    }
    return true;
}

static int tick_timer(void)
{
    struct itimerspec every = {{tick_seconds, 0}, {tick_seconds, 0}};
    int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (timer >= 0 && timerfd_settime(timer, 0, &every, NULL) != 0) {
        close(timer);
        return -1;
    }
    return timer;
}

const char *fuzz_timeout_artifact(const struct fuzz_setup *setup)
{
    glob_t matches;
    const char *found = NULL;
    memset(&matches, 0, sizeof matches);
    if (glob(fuzz_path(setup->arena, setup->scratch, "timeout-*"), 0, NULL, &matches) == 0) {
        found = fuzz_joined(setup->arena, matches.gl_pathv[0], "", "");
    }
    globfree(&matches);
    return found;
}

static long tree_used_ms(const struct rusage *usage)
{
    long seconds = (long)(usage->ru_utime.tv_sec + usage->ru_stime.tv_sec);
    long micro = (long)(usage->ru_utime.tv_usec + usage->ru_stime.tv_usec);
    return seconds * milliseconds + micro / milliseconds;
}

static bool confirm_run(const struct fuzz_setup *setup, const char *const *arguments, struct own_clock *clock, struct fuzz_outcome *outcome)
{
    struct isolate_plan plan = {arguments, setup->environment, setup->scratch, {setup->output_fd, setup->raw_fd, -1}, NULL, true, setup->readable};
    struct isolate_child child;
    if (!isolate_start(&plan, &child) || !isolate_go(&child)) {
        outcome->error = child.error;
        return false;
    }
    clock->started_ms = clock_ms();
    struct isolate_watch watch = {clock->timer, own_tick, clock};
    outcome->fate = isolate_finish(&child, fuzz_left_ms(setup), &watch);
    outcome->error = child.error;
    bool clean = outcome->fate.kind == isolate_exited && outcome->fate.code == 0;
    clock->over = clock->over || (!clean && tree_used_ms(&outcome->fate.usage) >= clock->limit_ms * tree_factor);
    return outcome->fate.kind != isolate_failed;
}

bool fuzz_watched_run(const struct fuzz_setup *setup, const char *const *arguments, struct fuzz_own *own, struct fuzz_outcome *outcome)
{
    struct own_clock clock = {tick_timer(), 0, own->limit_ms, 0, false};
    memset(outcome, 0, sizeof *outcome);
    bool ran = clock.timer >= 0 && confirm_run(setup, arguments, &clock, outcome);
    if (clock.timer >= 0) {
        close(clock.timer);
    }
    own->own_ms = clock.own_ms;
    own->over = clock.over;
    return ran;
}

bool fuzz_own_run(const struct fuzz_setup *setup, const char *const *arguments, long limit_ms, long *own_ms)
{
    struct fuzz_own own = {limit_ms, 0, false};
    struct fuzz_outcome outcome;
    bool ran = fuzz_watched_run(setup, arguments, &own, &outcome);
    *own_ms = own.own_ms;
    return ran && own.over;
}

static const char *staged_unit(const struct fuzz_setup *setup, const char *unit)
{
    struct stat before;
    struct text contents;
    char *seeds = fuzz_path(setup->arena, setup->work, "seed");
    if (stat(seeds, &before) != 0 || file_try_read(setup->arena, unit, &contents) != 0) {
        return NULL;
    }
    struct text sha = sha256_text(setup->arena, contents);
    char *copy = fuzz_path(setup->arena, seeds, arena_copy(setup->arena, sha.bytes, sha.length));
    if (access(copy, F_OK) == 0) {
        return copy;
    }
    struct timespec times[] = {before.st_atim, before.st_mtim};
    bool staged = fuzz_write(copy, contents) && utimensat(AT_FDCWD, copy, times, 0) == 0;
    return staged && utimensat(AT_FDCWD, seeds, times, 0) == 0 ? copy : NULL;
}

static bool scratch_fresh(const struct fuzz_setup *setup, const char *aside)
{
    return rename(setup->scratch, aside) == 0 && mkdir(setup->scratch, 0755) == 0 && mkdir(fuzz_path(setup->arena, setup->scratch, "grown"), 0755) == 0;
}

static void scratch_back(const struct fuzz_setup *setup, const char *aside)
{
    rename(setup->scratch, fuzz_path(setup->arena, setup->work, "scratch.confirm"));
    rename(aside, setup->scratch);
}

bool fuzz_timeout_confirmed(const struct fuzz_setup *setup, const char *unit, long *own_ms)
{
    const char *arguments[fuzz_replay_words];
    const char *copy = staged_unit(setup, unit);
    const char *aside = fuzz_path(setup->arena, setup->work, "scratch.budget");
    *own_ms = 0;
    if (copy == NULL || !scratch_fresh(setup, aside)) {
        return false;
    }
    fuzz_replay_arguments(setup, copy, arguments);
    bool over = fuzz_own_run(setup, arguments, (long)fuzz_unit_seconds * milliseconds, own_ms);
    scratch_back(setup, aside);
    return over;
}
