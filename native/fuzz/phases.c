#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

enum { margin_seconds = 240, milliseconds = 1000, nanoseconds_per_millisecond = 1000000, least_ms = 1, signal_base = 128, flag_bytes = 64, budget_words = 12 };

static long now_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

static long limit_ms(const struct fuzz_setup *setup)
{
    long left = setup->deadline_ms - now_ms();
    return left > least_ms ? left : least_ms;
}

bool fuzz_child_run(const struct fuzz_setup *setup, const char *const *arguments, bool counted, struct fuzz_outcome *outcome)
{
    struct isolate_plan plan = {arguments, setup->environment, setup->scratch, {setup->output_fd, setup->raw_fd, -1}, NULL, true};
    struct isolate_child child;
    memset(outcome, 0, sizeof *outcome);
    plan.filter = counted ? fuzz_exit_filter() : NULL;
    if (!isolate_start(&plan, &child) || !isolate_go(&child)) {
        outcome->error = child.error;
        return false;
    }
    struct fuzz_exit_watch watch = {child.listener, setup->binary_real, &setup->layout, &outcome->count};
    struct isolate_watch looking = {child.listener, fuzz_exit_ready, &watch};
    outcome->fate = isolate_finish(&child, limit_ms(setup), counted ? &looking : NULL);
    outcome->error = child.error;
    return outcome->fate.kind != isolate_failed;
}

static const char *flag(struct arena *arena, const char *name, unsigned long value)
{
    char *text = arena_allocate(arena, flag_bytes);
    snprintf(text, flag_bytes, "%s=%lu", name, value);
    return text;
}

static bool settle(struct fuzz_tally *tally, bool ran, const struct fuzz_outcome *outcome)
{
    if (!ran) {
        tally->stop = fuzz_stop_unavailable;
        tally->error = outcome->error;
        return false;
    }
    if (outcome->fate.kind == isolate_timed_out) {
        tally->stop = fuzz_stop_farm;
        return false;
    }
    tally->code = outcome->fate.kind == isolate_exited ? outcome->fate.code : signal_base + outcome->fate.code;
    return true;
}

static const char *artifact_prefix(const struct fuzz_setup *setup)
{
    return fuzz_joined(setup->arena, "-artifact_prefix=", setup->scratch, "/");
}

static void replay(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    const char *prefix = artifact_prefix(setup);
    for (size_t i = 0; i < corpus->count; i++) {
        const char *arguments[] = {setup->binary, "-runs=0", "-rss_limit_mb=0", prefix, corpus->entries[i].copy, NULL};
        struct fuzz_outcome outcome;
        bool ran = fuzz_child_run(setup, arguments, false, &outcome);
        if (!settle(tally, ran, &outcome)) {
            return;
        }
        if (tally->code != 0) {
            tally->replay_phase = true;
            tally->failed = i;
            return;
        }
        tally->replayed++;
    }
}

static void budget_arguments(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const char **arguments)
{
    const char *fixed[] = {setup->binary, "-seed=1", flag(setup->arena, "-runs", setup->runs), flag(setup->arena, "-max_total_time", setup->seconds),
                           "-close_fd_mask=3", "-reload=0", "-print_final_stats=1", artifact_prefix(setup)};
    size_t used = sizeof fixed / sizeof fixed[0];
    memcpy(arguments, fixed, sizeof fixed);
    if (corpus->seed_list != NULL) {
        arguments[used++] = corpus->seed_list;
    }
    arguments[used++] = fuzz_path(setup->arena, setup->scratch, "grown");
    arguments[used] = NULL;
}

static void budget(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    const char *arguments[budget_words];
    struct fuzz_outcome outcome;
    budget_arguments(setup, corpus, arguments);
    tally->budget_ran = true;
    bool ran = fuzz_child_run(setup, arguments, true, &outcome);
    if (!settle(tally, ran, &outcome)) {
        return;
    }
    tally->count = outcome.count;
    if (outcome.count.read && outcome.count.option != setup->runs) {
        tally->stop = fuzz_stop_layout;
    }
    tally->grown = fuzz_grown_count(setup);
}

long fuzz_deadline_ms(unsigned long seconds)
{
    return now_ms() + (long)((seconds + margin_seconds) * milliseconds);
}

void fuzz_phases_run(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    memset(tally, 0, sizeof *tally);
    replay(setup, corpus, tally);
    if (tally->stop == fuzz_stop_none && !tally->replay_phase && corpus->unnamed == 0) {
        budget(setup, corpus, tally);
    }
}
