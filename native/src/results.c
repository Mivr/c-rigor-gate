#include "results.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_read.h"
#include "pycheck.h"
#include "utf8.h"

#include <string.h>

static const char *const test_keys[] = {"id", "status", "asserts", "reason"};
static const char *const statuses[] = {"pass", "fail", "skip"};
static const char *const summary_keys[] = {"total", "passed"};

bool results_compile_test_id(struct arena *arena, struct regex *pattern)
{
    return regex_compile(arena, "[A-Za-z0-9_.+:-]+/[A-Za-z0-9_.+:-]+", pattern);
}

bool results_test_id(const struct regex *pattern, const struct json_value *value)
{
    return value->kind == JSON_STRING && regex_fullmatch(pattern, value->string);
}

static bool is_reason(const struct json_value *reason)
{
    if (reason == NULL) {
        return true;
    }
    return reason->kind == JSON_STRING && utf8_count_code_points(reason->string, reason->string.length) <= 1024;
}

static bool has_test_keys(const struct json_value *object)
{
    struct name_list optional = {test_keys, 4};
    return json_get_literal(object, "id") != NULL && json_get_literal(object, "status") != NULL &&
           json_get_literal(object, "asserts") != NULL && pycheck_only_keys(object, optional);
}

static const char *test_problem(const struct regex *pattern, const struct json_value *object)
{
    struct name_list known = {statuses, 3};
    if (!has_test_keys(object)) {
        return "test-keys";
    }
    const struct json_value *status = json_get_literal(object, "status");
    if (!results_test_id(pattern, json_get_literal(object, "id"))) {
        return "bad-id";
    }
    if (status->kind != JSON_STRING || !pycheck_name_in(status->string, known)) {
        return "bad-status";
    }
    if (!json_is_natural(json_get_literal(object, "asserts"))) {
        return "bad-asserts";
    }
    return is_reason(json_get_literal(object, "reason")) ? NULL : "bad-reason";
}

static const char *summary_problem(const struct json_value *object)
{
    struct name_list keys = {summary_keys, 2};
    const struct json_value *inner = json_get_literal(object, "summary");
    if (object->count != 1) {
        return "summary-keys";
    }
    if (!pycheck_exact_keys(inner, keys)) {
        return "bad-summary";
    }
    bool counts = json_is_natural(json_get_literal(inner, "total")) && json_is_natural(json_get_literal(inner, "passed"));
    return counts ? NULL : "bad-summary";
}

struct file_state {
    struct arena *arena;
    const struct regex *pattern;
    struct results_file *file;
    const struct json_value *summary;
    bool clean_only;
};

static struct json_value *file_problem(struct file_state *state, const char *rule)
{
    struct arena *arena = state->arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "file", json_string(arena, state->file->name));
    json_put_literal(arena, finding, "rule", json_literal(arena, rule));
    json_put_literal(arena, finding, "severity", json_literal(arena, "error"));
    json_append(arena, state->file->problems, finding);
    return finding;
}

static void malformed(struct file_state *state, size_t number, const char *reason)
{
    struct json_value *finding = file_problem(state, "malformed-line");
    json_put_literal(state->arena, finding, "line", json_integer(state->arena, (long long)number));
    json_put_literal(state->arena, finding, "reason", json_literal(state->arena, reason));
}

static const char *line_problem(struct file_state *state, struct text raw, struct json_value **object)
{
    struct failure ignored;
    failure_clear(&ignored);
    if (!json_parse(state->arena, raw, object, &ignored)) {
        return "not-json";
    }
    if ((*object)->kind != JSON_OBJECT) {
        return "not-object";
    }
    if (json_get_literal(*object, "summary") != NULL) {
        return summary_problem(*object);
    }
    return test_problem(state->pattern, *object);
}

static void add_record(struct file_state *state, const struct json_value *object, size_t number)
{
    struct test_records *records = &state->file->records;
    struct test_record record = {json_get_literal(object, "id")->string, json_get_literal(object, "status")->string,
                                 json_get_literal(object, "asserts"), json_get_literal(object, "reason"),
                                 state->file->name, number};
    records->items[records->count++] = record;
}

static void parse_line(struct file_state *state, struct text raw, size_t number)
{
    struct json_value *object = NULL;
    const char *problem = line_problem(state, raw, &object);
    bool is_summary = problem == NULL && json_get_literal(object, "summary") != NULL;
    if (state->summary != NULL) {
        malformed(state, number, is_summary ? "second-summary" : "line-after-summary");
        return;
    }
    if (problem != NULL) {
        malformed(state, number, problem);
        return;
    }
    const struct json_value *summary = json_get_literal(object, "summary");
    if (summary != NULL) {
        state->summary = summary;
    } else {
        add_record(state, object, number);
    }
}

static size_t count_passed(const struct test_records *records)
{
    size_t passed = 0;
    for (size_t i = 0; i < records->count; i++) {
        passed += text_is(records->items[i].status, "pass") ? 1 : 0;
    }
    return passed;
}

static void summary_findings(struct file_state *state)
{
    if (state->summary == NULL) {
        file_problem(state, "missing-summary");
        return;
    }
    struct arena *arena = state->arena;
    long long total = (long long)state->file->records.count;
    long long passed = (long long)count_passed(&state->file->records);
    struct json_value *summary_total = json_get_literal(state->summary, "total");
    struct json_value *summary_passed = json_get_literal(state->summary, "passed");
    if (json_number_equals(summary_total, total) && json_number_equals(summary_passed, passed)) {
        return;
    }
    struct json_value *finding = file_problem(state, "summary-mismatch");
    json_put_literal(arena, finding, "counted_total", json_integer(arena, total));
    json_put_literal(arena, finding, "counted_passed", json_integer(arena, passed));
    json_put_literal(arena, finding, "summary_total", summary_total);
    json_put_literal(arena, finding, "summary_passed", summary_passed);
}

static size_t line_capacity(struct text data)
{
    size_t count = 1;
    for (size_t i = 0; i < data.length; i++) {
        count += data.bytes[i] == '\n' ? 1 : 0;
    }
    return count;
}

static void parse_lines(struct file_state *state, struct text data)
{
    size_t start = 0;
    size_t number = 0;
    for (size_t i = 0; i <= data.length; i++) {
        if (i < data.length && data.bytes[i] != '\n') {
            continue;
        }
        if (state->clean_only && state->file->problems->count > 0) {
            return;
        }
        struct text line = {data.bytes + start, i - start};
        if (i < data.length || line.length > 0) {
            parse_line(state, line, ++number);
        }
        start = i + 1;
    }
}

static void parse_text(struct file_state *state, struct text data)
{
    struct results_file *file = state->file;
    file->records.items = arena_allocate(state->arena, line_capacity(data) * sizeof *file->records.items);
    file->records.count = 0;
    file->problems = json_new(state->arena, JSON_ARRAY);
    parse_lines(state, data);
    summary_findings(state);
}

bool results_parse_clean(struct arena *arena, const struct regex *pattern, struct text data, struct results_file *file)
{
    struct file_state state = {arena, pattern, file, NULL, true};
    parse_text(&state, data);
    return file->problems->count == 0;
}

bool results_parse_bytes(struct arena *arena, struct text name, struct text data, struct results_file *file)
{
    struct regex pattern;
    if (!results_compile_test_id(arena, &pattern)) {
        return false;
    }
    struct file_state state = {arena, &pattern, file, NULL, false};
    file->name = name;
    parse_text(&state, data);
    return true;
}

static bool not_a_directory(struct arena *arena, const char *directory, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "results path is not a directory: ");
    buffer_add_string(&message, directory);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

struct results_reader {
    struct arena *arena;
    struct failure *failure;
    struct results_files *files;
};

static bool read_named(struct results_reader *reader, const char *directory, struct text name)
{
    struct arena *arena = reader->arena;
    const char *path = directory_join(arena, directory, name);
    bool suffix = name.length >= 6 && memcmp(name.bytes + name.length - 6, ".jsonl", 6) == 0;
    struct text data;
    if (!suffix || !file_is_regular(path)) {
        return true;
    }
    struct results_file *file = &reader->files->items[reader->files->count++];
    return file_read(arena, path, &data, reader->failure) && results_parse_bytes(arena, name, data, file);
}

bool results_parse_directory(struct arena *arena, const char *directory, struct results_files *files, struct failure *failure)
{
    struct directory_listing listing;
    struct results_reader reader = {arena, failure, files};
    files->count = 0;
    if (!directory_exists(directory)) {
        return not_a_directory(arena, directory, failure);
    }
    if (!directory_list(arena, directory, &listing, failure)) {
        return false;
    }
    files->items = arena_allocate(arena, (listing.count + 1) * sizeof *files->items);
    for (size_t i = 0; i < listing.count; i++) {
        if (!read_named(&reader, directory, listing.names[i])) {
            return false;
        }
    }
    return true;
}

struct test_records results_flatten(struct arena *arena, const struct results_files *files)
{
    struct test_records all = {NULL, 0};
    size_t total = 0;
    for (size_t i = 0; i < files->count; i++) {
        total += files->items[i].records.count;
    }
    all.items = arena_allocate(arena, (total + 1) * sizeof *all.items);
    for (size_t i = 0; i < files->count; i++) {
        const struct test_records *records = &files->items[i].records;
        if (records->count > 0) {
            memcpy(all.items + all.count, records->items, records->count * sizeof *all.items);
        }
        all.count += records->count;
    }
    return all;
}
