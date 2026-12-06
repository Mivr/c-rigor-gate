#define _POSIX_C_SOURCE 200809L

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
#include <sys/resource.h>
#include <sys/time.h>

const double test_run_longest = 180;
static const double baseline_factor = 20;
static const double shortest_limit = 5;
static const double microseconds = 1e6;
static const int ctest_farm_status = 3;

struct run_files {
    const char *binary;
    const char *results;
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

static bool refuse_starved(struct work work, const struct timed_process *process)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "tool.py: a test ran ");
    buffer_add_signed(&message, (long long)process->wall);
    buffer_add_string(&message, " s against a limit of ");
    buffer_add_signed(&message, (long long)process->limit);
    buffer_add_string(&message, " s and spent most of it waiting for a processor: the worker is too busy for a result, and none is written");
    return tool_exit(work, &message);
}

static double seconds_of(struct timeval time)
{
    return (double)time.tv_sec + (double)time.tv_usec / microseconds;
}

static double children_processor(void)
{
    struct rusage usage;
    if (getrusage(RUSAGE_CHILDREN, &usage) != 0) {
        return 0;
    }
    return seconds_of(usage.ru_utime) + seconds_of(usage.ru_stime);
}

static bool run_binary(struct work work, const struct run_files *files, struct test_run *run)
{
    const char *const arguments[] = {files->binary, "--seed", "1", "--out", files->results, NULL};
    struct timed_process process = {.limit = run->limit};
    double processor_before = children_processor();
    if (!timed_process_run(work, arguments, &process)) {
        return false;
    }
    if (process.starved && children_processor() - processor_before < process.limit) {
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
    struct run_files files = {scratch_path(work.arena, scratch, "bin"), scratch_path(work.arena, scratch, "results.jsonl")};
    bool done = link_binary(work, run->command, files.binary) && run_binary(work, &files, run);
    bool closed = scratch_close(work, scratch);
    return done && closed;
}
