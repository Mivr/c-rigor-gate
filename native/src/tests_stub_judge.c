#include "tests_stub_judge.h"

#include "buffer.h"
#include "contract_task.h"
#include "file_io.h"
#include "json_read.h"
#include "pyrepr.h"
#include "results.h"
#include "test_ids.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

enum stub_mode { STUB_RELEASE, STUB_SAN, STUB_MODE_COUNT };
enum fail_kind { FAIL_CHECK, FAIL_CRASH, FAIL_TIMEOUT, FAIL_NO_CHECKS, FAIL_OTHER, FAIL_KIND_COUNT };
enum stub_path { TASK_PATH, PREVIOUS_PATH, RELEASE_PATH, SAN_PATH, EXPECTED_PATH, STUB_PATH_COUNT };
enum { KIND_PATTERN_COUNT = 4 };

static const char *const modes[] = {"release", "san"};
static const char *const fail_kinds[] = {"check", "crash", "timeout", "no-checks", "other"};
static const char crash_pattern[] = "(killed by signal [0-9]+|exited with status [0-9]+ (before|after) reporting|"
                                    "exited without reporting|invalid report from the test process|"
                                    "sanitizer report in a test that looked passing)";
static const char *const kind_patterns[] = {"[0-9]+ of [0-9]+ checks failed(;|$)", "timeout after [0-9]+ s(;|$)",
                                            "no checks executed(;|$)", crash_pattern};
static const char *const continued_patterns[] = {"[0-9]+ of [0-9]+ checks failed;", "timeout after [0-9]+ s;", "no checks executed;",
                                                 crash_pattern};
static const enum fail_kind pattern_kinds[] = {FAIL_CHECK, FAIL_TIMEOUT, FAIL_NO_CHECKS, FAIL_CRASH};

struct stub_inputs {
    const char *paths[STUB_PATH_COUNT];
    struct test_records results[STUB_MODE_COUNT];
    struct text_set expected;
    struct text_set previous;
    struct regex patterns[KIND_PATTERN_COUNT];
    struct regex continued[KIND_PATTERN_COUNT];
};

static bool fail_path(struct judge_context *context, const char *before, const char *path, const char *after)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, path);
    buffer_add_string(&message, after);
    return judge_internal_error(context, buffer_text(&message));
}

static bool ends_reason(const struct stub_inputs *inputs, size_t index, struct text reason)
{
    bool final_newline = reason.length > 0 && reason.bytes[reason.length - 1] == '\n';
    return regex_match(&inputs->patterns[index], reason) && (!final_newline || regex_match(&inputs->continued[index], reason));
}

static enum fail_kind fail_kind(const struct stub_inputs *inputs, const struct json_value *reason)
{
    if (reason == NULL || reason->kind != JSON_STRING) {
        return FAIL_OTHER;
    }
    for (size_t i = 0; i < KIND_PATTERN_COUNT; i++) {
        if (ends_reason(inputs, i, reason->string)) {
            return pattern_kinds[i];
        }
    }
    return FAIL_OTHER;
}

struct record_index {
    const struct test_record **items;
    size_t count;
};

static int compare_records(const void *left, const void *right)
{
    const struct test_record *first = *(const struct test_record *const *)left;
    const struct test_record *second = *(const struct test_record *const *)right;
    int order = text_compare(first->test_id, second->test_id);
    return order != 0 ? order : (first > second) - (first < second);
}

static struct record_index index_records(struct arena *arena, const struct test_records *records)
{
    struct record_index index = {arena_allocate(arena, (records->count + 1) * sizeof *index.items), records->count};
    for (size_t i = 0; i < records->count; i++) {
        index.items[i] = &records->items[i];
    }
    if (index.count > 1) {
        qsort(index.items, index.count, sizeof *index.items, compare_records);
    }
    return index;
}

static struct record_index records_of(const struct record_index *index, struct text test_id)
{
    size_t low = 0;
    size_t high = index->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        bool before = text_compare(index->items[middle]->test_id, test_id) < 0;
        low = before ? middle + 1 : low;
        high = before ? high : middle;
    }
    size_t end = low;
    while (end < index->count && text_equal(index->items[end]->test_id, test_id)) {
        end++;
    }
    struct record_index found = {index->items + low, end - low};
    return found;
}

struct stub_id {
    struct text test_id;
    size_t mode;
    long long *counts;
};

static struct json_value *id_finding(struct judge_context *context, const char *rule, enum severity severity,
                                     const struct stub_id *where)
{
    struct json_value *finding = judge_finding(context, rule, severity);
    json_put_literal(context->arena, finding, "id", json_string(context->arena, where->test_id));
    json_put_literal(context->arena, finding, "mode", json_literal(context->arena, modes[where->mode]));
    return finding;
}

static void judge_failures(struct judge_context *context, const struct stub_inputs *inputs, const struct stub_id *where,
                           const struct record_index *entries)
{
    bool timed_out = false;
    long long *counts = where->counts;
    for (size_t i = 0; i < entries->count; i++) {
        enum fail_kind kind = fail_kind(inputs, entries->items[i]->reason);
        counts[kind]++;
        timed_out = timed_out || kind == FAIL_TIMEOUT;
    }
    if (timed_out) {
        id_finding(context, "stub-timeout", SEVERITY_INFO, where);
    }
}

static void judge_id(struct judge_context *context, const struct stub_inputs *inputs, const struct stub_id *where,
                     const struct record_index *index)
{
    struct record_index entries = records_of(index, where->test_id);
    if (entries.count == 0) {
        id_finding(context, "missing-test", SEVERITY_ERROR, where);
        return;
    }
    for (size_t i = 0; i < entries.count; i++) {
        if (!text_is(entries.items[i]->status, "fail")) {
            struct json_value *finding = id_finding(context, "test-passes-on-stub", SEVERITY_ERROR, where);
            json_put_literal(context->arena, finding, "status", json_string(context->arena, entries.items[i]->status));
            return;
        }
    }
    judge_failures(context, inputs, where, &entries);
}

static struct json_value *mode_counts(struct arena *arena, const long long *counts)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < FAIL_KIND_COUNT; i++) {
        json_put_literal(arena, object, fail_kinds[i], json_integer(arena, counts[i]));
    }
    return object;
}

static void add_texts(struct arena *arena, struct json_value *list, const struct text_set *texts)
{
    for (size_t i = 0; i < texts->count; i++) {
        json_append(arena, list, json_string(arena, texts->items[i]));
    }
}

static struct json_value *judge_mode(struct judge_context *context, const struct stub_inputs *inputs,
                                     const struct text_set *new_ids, size_t mode)
{
    long long *counts = arena_allocate(context->arena, FAIL_KIND_COUNT * sizeof *counts);
    memset(counts, 0, FAIL_KIND_COUNT * sizeof *counts);
    struct record_index index = index_records(context->arena, &inputs->results[mode]);
    for (size_t i = 0; i < new_ids->count; i++) {
        struct stub_id where = {new_ids->items[i], mode, counts};
        judge_id(context, inputs, &where, &index);
    }
    return mode_counts(context->arena, counts);
}

static void judge_stubs(struct judge_context *context, const struct stub_inputs *inputs, struct text role)
{
    struct arena *arena = context->arena;
    struct text_set new_ids = text_set_minus(arena, &inputs->expected, &inputs->previous);
    struct json_value *kinds = json_new(arena, JSON_OBJECT);
    struct json_value *ids = json_new(arena, JSON_ARRAY);
    if (new_ids.count == 0) {
        judge_finding(context, "no-new-tests", SEVERITY_ERROR);
    }
    for (size_t mode = 0; mode < STUB_MODE_COUNT; mode++) {
        json_put_literal(arena, kinds, modes[mode], judge_mode(context, inputs, &new_ids, mode));
    }
    add_texts(arena, ids, &new_ids);
    struct json_value *metadata = context->result->metadata;
    json_put_literal(arena, metadata, "new_ids", ids);
    json_put_literal(arena, metadata, "new_count", json_integer(arena, (long long)new_ids.count));
    json_put_literal(arena, metadata, "fail_kinds", kinds);
    json_put_literal(arena, metadata, "role", json_string(arena, role));
}

static bool compile_patterns(struct arena *arena, struct stub_inputs *inputs)
{
    for (size_t i = 0; i < KIND_PATTERN_COUNT; i++) {
        if (!regex_compile(arena, kind_patterns[i], &inputs->patterns[i]) || !regex_compile(arena, continued_patterns[i], &inputs->continued[i])) {
            return false;
        }
    }
    return true;
}

static void add_problems(struct judge_context *context, const struct results_files *files, size_t mode)
{
    for (size_t i = 0; i < files->count; i++) {
        const struct json_value *problems = files->items[i].problems;
        for (size_t j = 0; j < problems->count; j++) {
            json_put_literal(context->arena, problems->items[j], "mode", json_literal(context->arena, modes[mode]));
            json_append(context->arena, context->result->findings, problems->items[j]);
        }
    }
}

static bool load_mode(struct judge_context *context, struct stub_inputs *inputs, size_t mode)
{
    struct results_files files;
    if (!judge_path(context, modes[mode], &inputs->paths[RELEASE_PATH + mode]) ||
        !results_parse_directory(context->arena, inputs->paths[RELEASE_PATH + mode], &files, context->failure)) {
        return false;
    }
    inputs->results[mode] = results_flatten(context->arena, &files);
    add_problems(context, &files, mode);
    return true;
}

static bool load_results(struct judge_context *context, struct stub_inputs *inputs)
{
    if (!judge_path(context, "previous", &inputs->paths[PREVIOUS_PATH])) {
        return false;
    }
    if (!file_is_regular(inputs->paths[PREVIOUS_PATH])) {
        return judge_internal_error(context, text_of("role test-author needs expected-tests.previous.json next to product.toml"));
    }
    for (size_t mode = 0; mode < STUB_MODE_COUNT; mode++) {
        if (!load_mode(context, inputs, mode)) {
            return false;
        }
    }
    if (!judge_path(context, "expected", &inputs->paths[EXPECTED_PATH])) {
        return false;
    }
    if (!file_is_regular(inputs->paths[EXPECTED_PATH])) {
        return fail_path(context, "missing ", inputs->paths[EXPECTED_PATH], "");
    }
    return test_ids_load(context, inputs->paths[EXPECTED_PATH], &inputs->expected) &&
           test_ids_load(context, inputs->paths[PREVIOUS_PATH], &inputs->previous);
}

static bool both_modes(const struct judge_context *context)
{
    for (size_t mode = 0; mode < STUB_MODE_COUNT; mode++) {
        const struct json_value *value = json_get_literal(context->manifest->inputs, modes[mode]);
        if (value == NULL || value->kind != JSON_STRING) {
            return false;
        }
    }
    return true;
}

static bool not_applicable(struct judge_context *context, struct text role)
{
    struct json_value *finding = judge_finding(context, "not-applicable", SEVERITY_INFO);
    json_put_literal(context->arena, finding, "role", json_string(context->arena, role));
    json_put_literal(context->arena, context->result->metadata, "role", json_string(context->arena, role));
    return true;
}

bool tests_stub_judge(struct judge_context *context)
{
    struct stub_inputs *inputs = arena_allocate(context->arena, sizeof *inputs);
    struct json_value *table = NULL;
    struct contract_task task;
    if (!judge_path(context, "task", &inputs->paths[TASK_PATH]) || !judge_read_toml(context, inputs->paths[TASK_PATH], 0, &table) ||
        !contract_task_load(context->arena, table, &task, context->failure)) {
        return false;
    }
    if (!text_is(task.role, "test-author")) {
        return not_applicable(context, task.role);
    }
    context->not_run = !both_modes(context);
    if (context->not_run) {
        return true;
    }
    if (!compile_patterns(context->arena, inputs) || !load_results(context, inputs)) {
        return false;
    }
    judge_stubs(context, inputs, task.role);
    return true;
}
