#include "test_run.h"

#include "buffer.h"
#include "file_io.h"
#include "look.h"
#include "normalise.h"
#include "process.h"
#include "pytext.h"
#include "scratch.h"
#include "timed_process.h"
#include "tool_error.h"

#include <stdio.h>

const double test_run_longest = 180;
static const double baseline_factor = 20;
static const double shortest_limit = 5;
static const int ctest_farm_status = 3;

struct run_files {
    const char *binary;
    const char *results;
    const char *waits;
};

double test_run_adaptive_limit(double wall, bool timed_out)
{
    double limit = baseline_factor * wall > shortest_limit ? baseline_factor * wall : shortest_limit;
    return timed_out || limit > test_run_longest ? test_run_longest : limit;
}

static bool link_binary(struct work work, const struct list *command, const char *binary)
{
    struct list words = {NULL, 0, 0};
    for (size_t i = 0; i < command->count; i++) {
        list_add_text(work.arena, &words, list_text(command, i));
    }
    list_add_text(work.arena, &words, text_of("-o"));
    list_add_text(work.arena, &words, text_of(binary));
    struct finished_process finished;
    if (!process_run(work, &words, &finished)) {
        return false;
    }
    if (finished.return_code == 0) {
        return true;
    }
    fwrite(finished.errors.bytes, 1, finished.errors.length, stderr);
    return tool_exit_status(work, "tool.py: linking failed with status ", finished.return_code);
}

static bool read_results(struct work work, const char *path, struct test_run *run)
{
    run->results = json_new(run->kept, JSON_NULL);
    struct text contents;
    if (!file_is_regular(path)) {
        return look_all_worked(work.arena, work.failure);
    }
    if (!file_read(work.arena, path, &contents, work.failure)) {
        return false;
    }
    if (!normalise_results(work, pytext_decode(work.arena, contents), &contents)) {
        return false;
    }
    struct text kept = {arena_copy(run->kept, contents.bytes, contents.length), contents.length};
    run->results = json_string(run->kept, kept);
    return true;
}

static const char blind_worker[] =
    "tool.py: a test reached its limit on a worker that does not say how long a test waits for a processor: the worker cannot tell a hang from "
    "its own load, and no result is written";

static bool refuse_starved(struct work work, const struct timed_process *process)
{
    if (process->blind) {
        return tool_exit_farm(work, blind_worker);
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "tool.py: a test ran 10 times its limit of ");
    buffer_add_signed(&message, (long long)process->limit);
    buffer_add_string(&message, " s and spent most of it waiting for a processor: the worker is too busy for a result, and none is written");
    return tool_exit_farm_message(work, &message);
}

static bool run_binary(struct work work, const struct run_files *files, struct test_run *run)
{
    const char *const arguments[] = {files->binary, "--seed", "1", "--out", files->results, NULL};
    struct timed_process process = {.limit = run->limit, .waits = files->waits};
    if (!timed_process_run(work, arguments, &process)) {
        return false;
    }
    if (process.starved) {
        return refuse_starved(work, &process);
    }
    if (!process.timed_out && process.status == ctest_farm_status) {
        return tool_exit_farm(work, "ctest: the farm starved a test of this run; nothing of it is kept");
    }
    if (!read_results(work, files->results, run)) {
        return false;
    }
    run->wall = process.wall;
    run->timed_out = process.timed_out;
    run->status = normalise_status(process.status, process.timed_out);
    return true;
}

struct json_value *test_run_record(const struct test_run *run)
{
    struct json_value *record = json_new(run->kept, JSON_OBJECT);
    json_put_literal(run->kept, record, "rc", json_integer(run->kept, run->status));
    json_put_literal(run->kept, record, "results", run->results);
    json_put_literal(run->kept, record, "timed_out", json_boolean(run->kept, run->timed_out));
    if (run->timed_out) {
        json_put_text(run->kept, record, "limit", text_of(run->limit < test_run_longest ? "adaptive" : "longest"));
    }
    return record;
}

bool test_run(struct work work, struct test_run *run)
{
    struct text scratch;
    if (!scratch_open(work, &scratch)) {
        return false;
    }
    struct run_files files = {
        scratch_path(work.arena, scratch, "bin"),
        scratch_path(work.arena, scratch, "results.jsonl"),
        scratch_path(work.arena, scratch, "waits"),
    };
    bool done = link_binary(work, run->command, files.binary) && run_binary(work, &files, run);
    bool closed = scratch_close(work, scratch);
    return done && closed;
}
