#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <signal.h>
#include <sys/syscall.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

long syscall(long number, ...);
int own_time_failures(struct arena *arena, const char *directory);

enum { mask_words = 16, word_bits = 64, hog_count = 7, limit_ms = 2000, quick_window_ms = 8000, starved_window_ms = 6000 };

enum { milliseconds = 1000, nanoseconds_per_millisecond = 1000000 };

struct own_case {
    const char *name;
    const char *arguments[4];
    bool pinned;
    bool hogs;
    bool over;
};

static const char spin[] = "while :; do :; done";
static const char own_hogs[] = "for n in 1 2 3 4 5 6 7; do (while :; do :; done) & done; while :; do :; done";

static const struct own_case own_cases[] = {
    {"a unit that sleeps past the limit is over it on its own time: the time it was blocked counts", {"/bin/sleep", "4", NULL}, false, false, true},
    {"a unit that ends at once is not over the limit", {"/bin/true", NULL}, false, false, false},
    {"a unit that spins while seven others share its processor is starved, not over the limit", {"/bin/sh", "-c", spin, NULL}, true, true, false},
    {"a unit whose processes together use twice the limit of processor time is over it", {"/bin/sh", "-c", own_hogs, NULL}, true, false, true},
};

static long clock_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

static void hogs_start(pid_t *hogs)
{
    for (int index = 0; index < hog_count; index++) {
        hogs[index] = fork();
        if (hogs[index] == 0) {
            for (;;) {
                continue;
            }
        }
    }
}

static void hogs_end(const pid_t *hogs)
{
    for (int index = 0; index < hog_count; index++) {
        if (hogs[index] > 0) {
            kill(hogs[index], SIGKILL);
            waitpid(hogs[index], NULL, 0);
        }
    }
}

static bool one_processor(unsigned long *before)
{
    unsigned long only[mask_words];
    long size = (long)(mask_words * sizeof *before);
    if (syscall(__NR_sched_getaffinity, 0L, size, before) <= 0) {
        return false;
    }
    memset(only, 0, sizeof only);
    for (int bit = 0; bit < mask_words * word_bits; bit++) {
        if ((before[bit / word_bits] >> (bit % word_bits)) & 1UL) {
            only[bit / word_bits] = 1UL << (bit % word_bits);
            break;
        }
    }
    return syscall(__NR_sched_setaffinity, 0L, size, only) == 0;
}

struct own_answer {
    bool over;
    long own_ms;
};

static bool runner_answer(struct fuzz_setup *setup, const struct own_case *one, struct own_answer *answer)
{
    int ends[2];
    if (pipe(ends) != 0) {
        return false;
    }
    pid_t runner = fork();
    if (runner == 0) {
        close(ends[0]);
        setup->deadline_ms = clock_ms() + (one->pinned ? starved_window_ms : quick_window_ms);
        answer->over = fuzz_own_run(setup, one->arguments, limit_ms, &answer->own_ms);
        _exit(write(ends[1], answer, sizeof *answer) == (ssize_t)sizeof *answer ? 0 : 1);
    }
    close(ends[1]);
    bool answered = runner > 0 && read(ends[0], answer, sizeof *answer) == (ssize_t)sizeof *answer;
    close(ends[0]);
    waitpid(runner, NULL, 0);
    return answered;
}

static bool own_case_holds(struct fuzz_setup *setup, const struct own_case *one)
{
    pid_t hogs[hog_count];
    unsigned long before[mask_words];
    struct own_answer answer = {false, 0};
    memset(hogs, 0, sizeof hogs);
    bool placed = !one->pinned || one_processor(before);
    if (one->hogs && placed) {
        hogs_start(hogs);
    }
    bool answered = placed && runner_answer(setup, one, &answer);
    hogs_end(hogs);
    if (one->pinned && placed) {
        syscall(__NR_sched_setaffinity, 0L, (long)sizeof before, before);
    }
    printf("# %s: own time %ld ms\n", one->arguments[0], answer.own_ms);
    return answered && answer.over == one->over;
}

int own_time_failures(struct arena *arena, const char *directory)
{
    struct fuzz_setup setup;
    int failures = 0;
    memset(&setup, 0, sizeof setup);
    setup.arena = arena;
    setup.scratch = directory;
    setup.output_fd = -1;
    setup.raw_fd = -1;
    for (size_t index = 0; index < sizeof own_cases / sizeof own_cases[0]; index++) {
        bool passed = own_case_holds(&setup, &own_cases[index]);
        printf("%s - %s\n", passed ? "ok" : "not ok", own_cases[index].name);
        failures += !passed;
    }
    return failures;
}
