#include "tests_judge.h"

#include "build_judge.h"
#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "pyaccess.h"
#include "pyvalue.h"
#include "test_ids.h"
#include "tests_gate.h"
#include "utf8.h"

#include <string.h>

static const char prerequisite[] = "the RE worker must allow personality(ADDR_NO_RANDOMIZE) (docs/toolchain.md, The farm prerequisite)";
static const char real_stack_release[] = "own srcs: -ftrivial-auto-var-init=uninitialized";
static const char real_stack_san[] = "detect_stack_use_after_return=0";
static const char real_stack_msan[] = "skipped (real_stack)";

enum attribute_position {
    ATTRIBUTE_MODULE,
    ATTRIBUTE_THREADS,
    ATTRIBUTE_REAL_STACK
};

struct sanitizer_plan {
    const char *mode;
    bool threads;
    struct json_value *document;
    struct json_value *attributes;
    struct text *labels;
    size_t count;
    struct text_set *ids;
    bool *chosen;
    struct json_value *real_stack;
};

static bool refuse_labels(struct judge_context *context, const struct json_value *items)
{
    struct json_value **sorted = arena_allocate(context->arena, (items->count + 1) * sizeof *sorted);
    memcpy(sorted, items->items, items->count * sizeof *sorted);
    if (!pyvalue_sort(judge_access(context), sorted, items->count)) {
        return false;
    }
    return pyaccess_raise_typed(judge_access(context), "expected string or bytes-like object, got '", sorted[0], "'");
}

static bool sorted_labels(struct judge_context *context, struct sanitizer_plan *plan)
{
    const struct json_value *items = NULL;
    if (!pyaccess_key(judge_access(context), plan->document, "attributes", &plan->attributes) ||
        !pyaccess_items(judge_access(context), plan->attributes, &items)) {
        return false;
    }
    plan->labels = arena_allocate(context->arena, (items->count + 1) * sizeof *plan->labels);
    plan->count = items->count;
    for (size_t i = 0; i < items->count; i++) {
        if (items->items[i]->kind != JSON_STRING) {
            return refuse_labels(context, items);
        }
        plan->labels[i] = items->items[i]->string;
    }
    text_sort(plan->labels, plan->count);
    return true;
}

static bool kept_in_name(unsigned long code_point)
{
    bool letter = (code_point | 32) >= 'a' && (code_point | 32) <= 'z';
    bool digit = code_point >= '0' && code_point <= '9';
    return letter || digit || code_point == '_' || code_point == '.' || code_point == '-';
}

static struct text result_file_name(struct arena *arena, size_t index, struct text label)
{
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_string(&name, index < 10 ? "00" : index < 100 ? "0" : "");
    buffer_add_unsigned(&name, index);
    buffer_add_byte(&name, '-');
    size_t offset = 0;
    while (offset < label.length) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(label, offset, &length);
        buffer_add_byte(&name, kept_in_name(code_point) ? (char)code_point : '_');
        offset += length;
    }
    buffer_add_string(&name, ".jsonl");
    return buffer_text(&name);
}

static bool no_release_results(struct judge_context *context, struct text label, const char *path)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "no release results for ");
    buffer_add_text(&message, label);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, path);
    return judge_internal_error(context, buffer_text(&message));
}

static bool release_ids_of(struct judge_context *context, struct sanitizer_plan *plan, const char *directory, size_t index)
{
    struct arena *arena = context->arena;
    struct text name = result_file_name(arena, index, plan->labels[index]);
    const char *path = directory_join(arena, directory, name);
    struct text data;
    struct results_file file;
    if (!file_is_regular(path)) {
        return no_release_results(context, plan->labels[index], path);
    }
    if (!file_read(arena, path, &data, context->failure) || !results_parse_bytes(arena, name, data, &file)) {
        return false;
    }
    struct text *names = arena_allocate(arena, (file.records.count + 1) * sizeof *names);
    for (size_t i = 0; i < file.records.count; i++) {
        names[i] = file.records.items[i].test_id;
    }
    text_set_build(arena, names, file.records.count, &plan->ids[index]);
    return true;
}

static bool release_ids(struct judge_context *context, struct sanitizer_plan *plan)
{
    const char *directory = NULL;
    if (!judge_path(context, "release", &directory)) {
        return false;
    }
    plan->ids = arena_allocate(context->arena, (plan->count + 1) * sizeof *plan->ids);
    plan->chosen = arena_allocate(context->arena, (plan->count + 1) * sizeof *plan->chosen);
    for (size_t i = 0; i < plan->count; i++) {
        if (!release_ids_of(context, plan, directory, i)) {
            return false;
        }
    }
    return true;
}

static bool attribute(struct judge_context *context, const struct sanitizer_plan *plan, size_t index, struct json_value **value)
{
    struct pyaccess access = judge_access(context);
    struct json_value *pair = NULL;
    return pyaccess_key_text(access, plan->attributes, plan->labels[index], &pair) &&
           pyaccess_index(access, pair, plan->threads ? ATTRIBUTE_THREADS : ATTRIBUTE_MODULE, value);
}

static bool real_stack_of(const struct sanitizer_plan *plan, size_t index)
{
    const struct json_value *entry = json_get(plan->attributes, plan->labels[index]);
    bool listed = entry != NULL && entry->kind == JSON_ARRAY && entry->count > ATTRIBUTE_REAL_STACK;
    return listed && json_is_truthy(entry->items[ATTRIBUTE_REAL_STACK]);
}

static void note_real_stack(struct judge_context *context, struct sanitizer_plan *plan, size_t index)
{
    struct arena *arena = context->arena;
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, entry, "target", json_string(arena, plan->labels[index]));
    json_put_literal(arena, entry, "release", json_literal(arena, real_stack_release));
    json_put_literal(arena, entry, "san", json_literal(arena, real_stack_san));
    json_put_literal(arena, entry, "msan", json_literal(arena, real_stack_msan));
    json_append(arena, plan->real_stack, entry);
    plan->chosen[index] = false;
}

static struct text package_of(struct text label)
{
    size_t length = label.length;
    while (length > 0 && label.bytes[length - 1] != ':') {
        length--;
    }
    return (struct text){label.bytes, length > 0 ? length - 1 : label.length};
}

static const struct json_value *test_of(const struct sanitizer_plan *plan, size_t index)
{
    const struct json_value *entry = json_get(plan->attributes, plan->labels[index]);
    bool listed = entry != NULL && entry->kind == JSON_ARRAY && entry->count > ATTRIBUTE_MODULE;
    return listed && entry->items[ATTRIBUTE_MODULE]->kind == JSON_STRING ? entry->items[ATTRIBUTE_MODULE] : NULL;
}

static bool same_package(const struct sanitizer_plan *plan, size_t left, size_t right)
{
    const struct json_value *first = test_of(plan, left);
    const struct json_value *second = test_of(plan, right);
    return first != NULL && second != NULL && text_equal(package_of(first->string), package_of(second->string));
}

static bool only_real_stack(const struct sanitizer_plan *plan, size_t index)
{
    for (size_t other = 0; other < plan->count; other++) {
        bool earlier = other < index && real_stack_of(plan, other);
        if (same_package(plan, index, other) && (earlier || !real_stack_of(plan, other))) {
            return false;
        }
    }
    return true;
}

static void real_stack_test(struct judge_context *context, const struct sanitizer_plan *plan, size_t index)
{
    struct arena *arena = context->arena;
    struct text label = test_of(plan, index)->string;
    struct json_value *finding = judge_finding(context, "real-stack-test", SEVERITY_INFO);
    json_put_literal(arena, finding, "target", json_string(arena, label));
    json_put_literal(arena, finding, "module", json_string(arena, package_of(label)));
    if (only_real_stack(plan, index)) {
        finding = judge_finding(context, "real-stack-only", SEVERITY_ERROR);
        json_put_literal(arena, finding, "module", json_string(arena, package_of(label)));
    }
}

static void real_stack_findings(struct judge_context *context, const struct sanitizer_plan *plan)
{
    for (size_t i = 0; !plan->threads && i < plan->count; i++) {
        if (test_of(plan, i) != NULL && real_stack_of(plan, i)) {
            real_stack_test(context, plan, i);
        }
    }
}

static bool msan_scope(struct judge_context *context, struct sanitizer_plan *plan, const struct json_value *blockers, size_t index)
{
    struct json_value *module = NULL;
    if (blockers->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(judge_access(context), blockers, "get");
    }
    if (!attribute(context, plan, index, &module)) {
        return false;
    }
    if (!pyvalue_hashable(judge_access(context), module)) {
        return false;
    }
    struct json_value *library = module->kind == JSON_STRING ? json_get(blockers, module->string) : NULL;
    plan->chosen[index] = library == NULL || library->kind == JSON_NULL;
    if (!plan->chosen[index]) {
        struct json_value *finding = judge_finding(context, "msan-not-applicable", SEVERITY_INFO);
        json_put_literal(context->arena, finding, "target", module);
        json_put_literal(context->arena, finding, "library", library);
    }
    return true;
}

static bool scope_one(struct judge_context *context, struct sanitizer_plan *plan, const struct json_value *blockers, size_t index)
{
    struct json_value *threads = NULL;
    if (plan->threads && !attribute(context, plan, index, &threads)) {
        return false;
    }
    if (plan->threads) {
        plan->chosen[index] = json_is_truthy(threads);
    } else if (real_stack_of(plan, index)) {
        note_real_stack(context, plan, index);
    } else {
        return msan_scope(context, plan, blockers, index);
    }
    return true;
}

static bool scope(struct judge_context *context, struct sanitizer_plan *plan, size_t *chosen)
{
    struct json_value *blockers = NULL;
    plan->real_stack = json_new(context->arena, JSON_ARRAY);
    if (!pyaccess_key(judge_access(context), plan->document, "blockers", &blockers)) {
        return false;
    }
    *chosen = 0;
    for (size_t i = 0; i < plan->count; i++) {
        if (!scope_one(context, plan, blockers, i)) {
            return false;
        }
        *chosen += plan->chosen[i] ? 1 : 0;
    }
    return true;
}

static struct text_set wanted_ids(struct arena *arena, const struct sanitizer_plan *plan, const struct text_set *expected)
{
    size_t total = 0;
    for (size_t i = 0; i < plan->count; i++) {
        total += plan->chosen[i] == plan->threads ? plan->ids[i].count : 0;
    }
    struct text *names = arena_allocate(arena, (total + 1) * sizeof *names);
    struct text_set covered = {names, 0};
    for (size_t i = 0; i < plan->count; i++) {
        if (plan->chosen[i] == plan->threads && plan->ids[i].count > 0) {
            memcpy(names + covered.count, plan->ids[i].items, plan->ids[i].count * sizeof *names);
            covered.count += plan->ids[i].count;
        }
    }
    text_set_build(arena, names, covered.count, &covered);
    return plan->threads ? text_set_meet(arena, expected, &covered) : text_set_minus(arena, expected, &covered);
}

static bool built_findings(struct judge_context *context, const struct sanitizer_plan *plan, size_t *found)
{
    struct pyaccess access = judge_access(context);
    struct json_value *build = NULL;
    struct json_value *exit_code = NULL;
    struct json_value *startup = NULL;
    if (!pyaccess_key(access, plan->document, "build", &build) || !pyaccess_key(access, build, "exit_code", &exit_code)) {
        return false;
    }
    bool failed = !json_number_equals(exit_code, 0);
    if (failed && !pyaccess_key(access, build, "startup", &startup)) {
        return false;
    }
    json_put_literal(context->arena, context->result->metadata, "exit_code", exit_code);
    if (failed && json_is_truthy(startup)) {
        struct json_value *finding = judge_finding(context, "sanitizer-startup", SEVERITY_ERROR);
        json_put_literal(context->arena, finding, "mode", json_literal(context->arena, plan->mode));
        json_put_literal(context->arena, finding, "prerequisite", json_literal(context->arena, prerequisite));
        *found = 1;
        return true;
    }
    return build_mode_findings(context, plan->mode, build, found);
}

static void put_targets(struct judge_context *context, const struct sanitizer_plan *plan)
{
    struct arena *arena = context->arena;
    struct json_value *targets = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < plan->count; i++) {
        if (plan->chosen[i]) {
            json_append(arena, targets, json_string(arena, plan->labels[i]));
        }
    }
    json_put_literal(arena, context->result->metadata, "mode", json_literal(arena, plan->mode));
    json_put_literal(arena, context->result->metadata, "targets", targets);
    if (plan->real_stack->count > 0) {
        json_put_literal(arena, context->result->metadata, "real_stack", plan->real_stack);
    }
}

static bool judge_results(struct judge_context *context, const struct text_set *wanted)
{
    struct results_files files;
    struct approval_set approvals;
    struct tests_inputs inputs = {wanted, NULL, &files, &approvals, false};
    const char *path = NULL;
    if (!tests_gate_presence_only(context, 0, &inputs.presence_only) || !judge_path(context, "results", &path) ||
        !results_parse_directory(context->arena, path, &files, context->failure) ||
        !tests_gate_load_approvals(context, &approvals)) {
        return false;
    }
    return tests_gate_judge(context, &inputs);
}

static bool judge_chosen(struct judge_context *context, const struct sanitizer_plan *plan)
{
    struct text_set expected;
    const char *path = NULL;
    size_t found = 0;
    if (!judge_path(context, "expected", &path) || !test_ids_load(context, path, &expected)) {
        return false;
    }
    struct text_set wanted = wanted_ids(context->arena, plan, &expected);
    if (!built_findings(context, plan, &found)) {
        return false;
    }
    return found > 0 || judge_results(context, &wanted);
}

bool sanitizer_tests_judge(struct judge_context *context)
{
    struct sanitizer_plan plan;
    const char *path = NULL;
    size_t chosen = 0;
    memset(&plan, 0, sizeof plan);
    plan.threads = text_is(context->manifest->gate, "tests-tsan");
    plan.mode = plan.threads ? "tsan" : "msan";
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &plan.document) ||
        !sorted_labels(context, &plan) || !release_ids(context, &plan) || !scope(context, &plan, &chosen)) {
        return false;
    }
    put_targets(context, &plan);
    real_stack_findings(context, &plan);
    if (chosen == 0) {
        judge_finding(context, plan.threads ? "no-threaded-tests" : "no-msan-targets", SEVERITY_INFO);
        return true;
    }
    return judge_chosen(context, &plan);
}
