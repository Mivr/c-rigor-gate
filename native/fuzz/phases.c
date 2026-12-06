#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "file_io.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

enum {
    margin_seconds = 240,
    milliseconds = 1000,
    nanoseconds_per_millisecond = 1000000,
    least_ms = 1,
    signal_base = 128,
    flag_bytes = 64,
    budget_words = 13,
    tamper_exit = 137
};

static long now_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

long fuzz_left_ms(const struct fuzz_setup *setup)
{
    long left = setup->deadline_ms - now_ms();
    return left > least_ms ? left : least_ms;
}

bool fuzz_child_run(const struct fuzz_setup *setup, const char *const *arguments, struct fuzz_outcome *outcome)
{
    struct isolate_plan plan = {arguments, setup->environment, setup->scratch, {setup->output_fd, setup->raw_fd, -1}, NULL, true, setup->readable};
    struct isolate_child child;
    memset(outcome, 0, sizeof *outcome);
    if (!isolate_start(&plan, &child) || !isolate_go(&child)) {
        outcome->error = child.error;
        return false;
    }
    outcome->fate = isolate_finish(&child, fuzz_left_ms(setup), NULL);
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

void fuzz_replay_arguments(const struct fuzz_setup *setup, const char *input, const char **arguments)
{
    const char *timeout = flag(setup->arena, "-timeout", fuzz_unit_seconds);
    const char *fixed[] = {setup->binary, "-runs=0", "-rss_limit_mb=0", timeout, artifact_prefix(setup), input, NULL};
    memcpy(arguments, fixed, sizeof fixed);
}

static bool replay_one(const struct fuzz_setup *setup, const char *input, struct fuzz_tally *tally)
{
    const char *arguments[fuzz_replay_words];
    struct fuzz_own own = {(long)fuzz_unit_seconds * milliseconds, 0, false};
    struct fuzz_outcome outcome;
    fuzz_replay_arguments(setup, input, arguments);
    bool ran = fuzz_watched_run(setup, arguments, &own, &outcome);
    if (ran && own.over) {
        tally->unit_timeout = true;
        tally->unit_own_ms = own.own_ms;
        tally->code = fuzz_timeout_exit;
        return true;
    }
    return settle(tally, ran, &outcome);
}

void fuzz_replay(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    for (size_t i = 0; i < corpus->count; i++) {
        if (!replay_one(setup, corpus->entries[i].copy, tally)) {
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
                           "-close_fd_mask=3", "-reload=0", "-print_final_stats=1",
                           flag(setup->arena, "-timeout", fuzz_unit_seconds), artifact_prefix(setup)};
    size_t used = sizeof fixed / sizeof fixed[0];
    memcpy(arguments, fixed, sizeof fixed);
    if (corpus->seed_list != NULL) {
        arguments[used++] = corpus->seed_list;
    }
    arguments[used++] = fuzz_path(setup->arena, setup->scratch, "grown");
    arguments[used] = NULL;
}

static void entries_ready(const struct fuzz_setup *setup, struct fuzz_entries *entries, struct fuzz_trace_hooks *hooks)
{
    memset(entries, 0, sizeof *entries);
    entries->setup = setup;
    entries->code = setup->code;
    entries->hang_limit_ms = (long)fuzz_unit_seconds * milliseconds;
    fuzz_entries_hooks(entries, hooks);
}

static bool replay_hung(const struct fuzz_entries *entries, struct fuzz_tally *tally)
{
    if (!entries->hung || entries->tampered) {
        return false;
    }
    tally->unit_timeout = true;
    tally->unit_own_ms = entries->hang_own_ms;
    tally->code = fuzz_timeout_exit;
    return true;
}

static bool replay_traced(const struct fuzz_setup *setup, const char *input, struct fuzz_tally *tally)
{
    static struct fuzz_entries entries;
    static struct fuzz_trace_hooks hooks;
    static struct fuzz_outcome outcome;
    const char *arguments[fuzz_replay_words];
    fuzz_replay_arguments(setup, input, arguments);
    entries_ready(setup, &entries, &hooks);
    bool ran = fuzz_traced_run(setup, arguments, &hooks, &outcome) && !entries.failed;
    if (ran && replay_hung(&entries, tally)) {
        return true;
    }
    if (!settle(tally, ran, &outcome)) {
        return false;
    }
    fuzz_exit_settle(&entries, tally);
    tally->tampered = entries.tampered || entries.counted == 0;
    tally->code = tally->tampered && tally->code == 0 ? tamper_exit : tally->code;
    return true;
}

static void alone_merged(const char *kept, const struct fuzz_tally *alone, struct fuzz_tally *tally)
{
    tally->tampered = tally->tampered || alone->tampered;
    tally->unchecked = tally->unchecked || alone->unchecked;
    if (alone->code != 0) {
        tally->unit = kept;
        tally->code = tally->code != 0 ? tally->code : alone->code;
        tally->unit_timeout = tally->unit_timeout || alone->unit_timeout;
        tally->unit_own_ms = alone->unit_own_ms;
    }
}

static void leak_replayed(const struct fuzz_setup *setup, const char *kept, size_t index, struct fuzz_tally *tally)
{
    struct text unit = {"", 0};
    struct fuzz_tally alone;
    char name[flag_bytes];
    snprintf(name, sizeof name, "leak-unit-%zu", index);
    const char *copy = fuzz_path(setup->arena, setup->scratch, name);
    memset(&alone, 0, sizeof alone);
    if (file_try_read(setup->arena, kept, &unit) != 0 || !fuzz_write(copy, unit)) {
        tally->stop = fuzz_stop_unavailable;
        return;
    }
    if (!replay_traced(setup, copy, &alone)) {
        tally->stop = alone.stop;
        tally->error = alone.error;
        return;
    }
    alone_merged(kept, &alone, tally);
}

static void leaks(const struct fuzz_setup *setup, const struct fuzz_entries *entries, struct fuzz_tally *tally)
{
    for (size_t i = 0; i < entries->leaks && tally->unit == NULL && tally->stop == fuzz_stop_none; i++) {
        leak_replayed(setup, entries->leak_paths[i], i, tally);
    }
}

static void hung(const struct fuzz_setup *setup, const struct fuzz_entries *entries, struct fuzz_tally *tally)
{
    const char *path = fuzz_path(setup->arena, setup->work, "hang-unit");
    tally->unit_timeout = true;
    tally->budget_hang = true;
    tally->unit_own_ms = entries->hang_own_ms;
    tally->code = fuzz_timeout_exit;
    if (entries->unit_known && fuzz_write(path, (struct text){entries->unit, entries->unit_length})) {
        tally->unit = path;
    }
}

static void budget_counted(const struct fuzz_entries *entries, struct fuzz_tally *tally)
{
    fuzz_exit_settle(entries, tally);
    tally->released = entries->released;
    tally->lingered = entries->lingered;
    tally->count = fuzz_entries_count(entries);
    tally->count.runs = tally->code != 0 ? entries->counted : tally->count.runs;
    tally->tampered = entries->tampered;
    tally->code = entries->tampered && tally->code == 0 ? tamper_exit : tally->code;
}

static bool budget_traced(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_entries *entries, struct fuzz_outcome *outcome)
{
    static const char *arguments[budget_words];
    static struct fuzz_trace_hooks hooks;
    entries_ready(setup, entries, &hooks);
    budget_arguments(setup, corpus, arguments);
    return fuzz_traced_run(setup, arguments, &hooks, outcome) && !entries->failed;
}

static void budget(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    static struct fuzz_entries entries;
    static struct fuzz_outcome outcome;
    tally->budget_ran = true;
    long started = now_ms();
    bool ran = budget_traced(setup, corpus, &entries, &outcome);
    tally->budget_ms = now_ms() - started;
    if (ran && entries.hung && !entries.tampered) {
        budget_counted(&entries, tally);
        hung(setup, &entries, tally);
        return;
    }
    if (settle(tally, ran, &outcome)) {
        budget_counted(&entries, tally);
        tally->grown = fuzz_grown_count(setup);
        leaks(setup, &entries, tally);
    }
}

static const char *timed_out_input(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    if (tally->stop != fuzz_stop_none || tally->code != fuzz_timeout_exit || tally->unit_timeout) {
        return NULL;
    }
    return tally->replay_phase ? corpus->entries[tally->failed].copy : fuzz_timeout_artifact(setup);
}

static void timeout_check(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    const char *artifact = timed_out_input(setup, corpus, tally);
    if (artifact == NULL) {
        return;
    }
    tally->unit_timeout = true;
    if (!fuzz_timeout_confirmed(setup, artifact, &tally->unit_own_ms)) {
        tally->stop = fuzz_stop_unconfirmed;
    }
}

long fuzz_deadline_ms(unsigned long seconds)
{
    return now_ms() + (long)((seconds + margin_seconds) * milliseconds);
}

void fuzz_phases_run(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally)
{
    memset(tally, 0, sizeof *tally);
    fuzz_replay(setup, corpus, tally);
    if (tally->stop == fuzz_stop_none && !tally->replay_phase && corpus->unnamed == 0) {
        budget(setup, corpus, tally);
    }
    timeout_check(setup, corpus, tally);
}
