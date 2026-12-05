#define _POSIX_C_SOURCE 200809L

#include "stage_parts.h"

#include "file_io.h"
#include "interrupts.h"
#include "json_read.h"
#include "stage_attempt.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { PAUSE_NANOSECONDS = 200000000, WORKER_FAILED = 1, DECIMAL = 10 };

struct part {
    struct attempt attempt;
    long long number;
    long long items;
    pid_t worker;
    int tries;
    bool is_done;
};

struct crew {
    const struct grading *grading;
    struct part *parts;
    struct stage_parts shape;
    size_t count;
    size_t running;
    struct event_summary *total;
};

static const char *number_text(struct arena *arena, long long number)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_signed(&text, number);
    return buffer_text(&text).bytes;
}

static void write_failure(const struct part *part)
{
    const struct grading *grading = part->attempt.grading;
    struct buffer text;
    struct failure ignored;
    failure_clear(&ignored);
    buffer_start(&text, grading->arena);
    buffer_add_string(&text, grading->failure->kind);
    buffer_add_byte(&text, '\n');
    buffer_add_text(&text, grading->failure->message);
    file_write_atomic(grading->arena, stage_attempt_path(&part->attempt, ".failure"), buffer_text(&text), &ignored);
}

static void work(const struct part *part)
{
    const struct grading *grading = part->attempt.grading;
    struct child_result result;
    bool is_launched = stage_attempt_launch(&part->attempt, &result) &&
                       file_write_atomic(grading->arena, stage_attempt_path(&part->attempt, ".code"),
                                         text_of(number_text(grading->arena, result.code)), grading->failure);
    if (!is_launched) {
        write_failure(part);
    }
    _exit(is_launched ? EXIT_SUCCESS : WORKER_FAILED);
}

static bool start(struct crew *crew, struct part *part)
{
    const struct grading *grading = crew->grading;
    part->tries++;
    part->attempt.why = text_of("");
    part->worker = fork();
    if (part->worker == 0) {
        work(part);
    }
    crew->running += part->worker > 0 ? 1 : 0;
    return part->worker > 0 || file_os_error(grading->arena, errno, NULL, grading->failure);
}

static bool raise_told(const struct part *part)
{
    const struct grading *grading = part->attempt.grading;
    struct text told;
    if (!file_read(grading->arena, stage_attempt_path(&part->attempt, ".failure"), &told, grading->failure)) {
        return false;
    }
    const char *end = memchr(told.bytes, '\n', told.length);
    if (end == NULL) {
        return grading_refuse(grading, "a Buck2 command ended without a word: ", text_of(part->attempt.record));
    }
    const char *kind = arena_copy(grading->arena, told.bytes, (size_t)(end - told.bytes));
    return failure_raise(grading->failure, kind, (struct text){end + 1, told.length - (size_t)(end - told.bytes) - 1});
}

static bool recall(const struct part *part, int status, struct child_result *result)
{
    const struct grading *grading = part->attempt.grading;
    struct text code;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != EXIT_SUCCESS) {
        return raise_told(part);
    }
    if (!file_read(grading->arena, stage_attempt_path(&part->attempt, ".out"), &result->output, grading->failure) ||
        !file_read(grading->arena, stage_attempt_path(&part->attempt, ".err"), &result->errors, grading->failure) ||
        !file_read(grading->arena, stage_attempt_path(&part->attempt, ".code"), &code, grading->failure)) {
        return false;
    }
    result->code = (int)strtol(arena_copy(grading->arena, code.bytes, code.length), NULL, DECIMAL);
    return true;
}

static bool is_this_part(const struct part *part, const struct stage_answer *answer)
{
    const struct json_value *number = json_get_literal(answer->document, "part");
    const struct json_value *items = json_get_literal(answer->document, "modules");
    return (json_is_integer(number) && number->integer == part->number && json_is_integer(items) && items->integer == part->items) ||
           grading_refuse(part->attempt.grading, "a Buck2 command answered for another part: ", text_of(part->attempt.record));
}

static bool finish(struct crew *crew, struct part *part, int status)
{
    struct child_result result;
    struct stage_answer answer = {.tree = part->attempt.stage->tree};
    crew->running--;
    part->worker = 0;
    if (recall(part, status, &result) && stage_attempt_finish(&part->attempt, &result, &answer) && is_this_part(part, &answer)) {
        part->is_done = true;
        stage_parts_add(crew->grading->arena, crew->total, &answer.events);
        return true;
    }
    if (part->tries > 1 || part->attempt.why.length == 0) {
        return false;
    }
    failure_clear(crew->grading->failure);
    return stage_attempt_print_retry(&part->attempt);
}

static struct part *waiting(const struct crew *crew)
{
    struct part *found = NULL;
    for (size_t i = crew->count; i > 0; i--) {
        struct part *part = &crew->parts[i - 1];
        found = !part->is_done && part->worker == 0 ? part : found;
    }
    return found;
}

static bool is_finished(const struct crew *crew)
{
    bool is_finished = true;
    for (size_t i = 0; i < crew->count; i++) {
        is_finished = is_finished && crew->parts[i].is_done;
    }
    return is_finished;
}

static bool fill(struct crew *crew)
{
    bool is_well = true;
    for (struct part *next = waiting(crew); is_well && next != NULL && crew->running < crew->shape.at_once; next = waiting(crew)) {
        is_well = start(crew, next);
    }
    return is_well;
}

static void pause_a_while(void)
{
    const struct timespec pause = {0, PAUSE_NANOSECONDS};
    nanosleep(&pause, NULL);
}

static bool reap(struct crew *crew)
{
    bool is_well = true;
    bool has_ended = false;
    for (size_t i = 0; i < crew->count && is_well; i++) {
        struct part *part = &crew->parts[i];
        int status = 0;
        if (part->worker > 0 && waitpid(part->worker, &status, WNOHANG) == part->worker) {
            has_ended = true;
            is_well = finish(crew, part, status);
        }
    }
    if (!has_ended) {
        pause_a_while();
    }
    return is_well;
}

static void stop_all(struct crew *crew)
{
    for (size_t i = 0; i < crew->count; i++) {
        if (crew->parts[i].worker > 0) {
            kill(crew->parts[i].worker, SIGTERM);
        }
    }
    for (size_t i = 0; i < crew->count; i++) {
        int status = 0;
        while (crew->parts[i].worker > 0 && waitpid(crew->parts[i].worker, &status, 0) < 0 && errno == EINTR) {
        }
        crew->parts[i].worker = 0;
    }
}

static bool run_crew(struct crew *crew)
{
    bool is_well = true;
    while (is_well && !is_finished(crew) && !interrupts_came()) {
        is_well = fill(crew) && reap(crew);
    }
    stop_all(crew);
    return is_well && (!interrupts_came() || file_os_error(crew->grading->arena, EINTR, NULL, crew->grading->failure));
}

static void open_part(struct crew *crew, const struct stage *stage, size_t index)
{
    struct part *part = &crew->parts[index];
    size_t left = crew->shape.items - index * crew->shape.per_part;
    stage_attempt_open(crew->grading, stage, number_text(crew->grading->arena, (long long)index + 1), &part->attempt);
    part->number = (long long)index + 1;
    part->items = (long long)(left < crew->shape.per_part ? left : crew->shape.per_part);
    part->worker = 0;
    part->tries = 0;
    part->is_done = false;
}

bool stage_run_parts(const struct grading *grading, const struct stage *stage, struct stage_parts parts, struct event_summary *total)
{
    size_t count = parts.per_part == 0 ? 0 : (parts.items + parts.per_part - 1) / parts.per_part;
    struct crew crew = {grading, arena_allocate(grading->arena, (count + 1) * sizeof *crew.parts), parts, count, 0, total};
    for (size_t i = 0; i < count; i++) {
        open_part(&crew, stage, i);
    }
    if (count == 0 || !stage_attempt_plan(&crew.parts[0].attempt)) {
        return count == 0;
    }
    for (size_t i = 1; i < count; i++) {
        crew.parts[i].attempt.ident = crew.parts[0].attempt.ident;
    }
    return run_crew(&crew);
}

static void add_platform(struct arena *arena, struct event_summary *into, const struct json_member *member)
{
    static const char *const keys[] = {"executed_actions", "cached_actions"};
    struct json_value *counts = json_get(into->platforms, member->key);
    if (counts == NULL) {
        counts = json_new(arena, JSON_OBJECT);
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            json_put_literal(arena, counts, keys[i], json_integer(arena, 0));
        }
        json_put(arena, into->platforms, member->key, counts);
    }
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        json_get_literal(counts, keys[i])->integer += json_get_literal(member->value, keys[i])->integer;
    }
}

void stage_parts_add(struct arena *arena, struct event_summary *into, const struct event_summary *from)
{
    into->executed += from->executed;
    into->cached += from->cached;
    if (into->platforms == NULL) {
        into->platforms = json_new(arena, JSON_OBJECT);
    }
    for (size_t i = 0; from->platforms != NULL && i < from->platforms->count; i++) {
        add_platform(arena, into, &from->platforms->members[i]);
    }
}
