#include "perf_targets_judge.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "perf_judge.h"
#include "role_judge.h"

#include <stdlib.h>
#include <string.h>

enum perf_frame_depth { POLICY_FRAMES = 4, BUNDLE_FRAMES = 2, TASK_FRAMES = 1 };

struct target_records {
    const struct perf_target *target;
    struct perf_records records;
    enum perf_usable usable;
    struct json_value *exceeded;
};

bool perf_targets_of(struct judge_context *context, struct perf_frames frames, struct perf_bundle *bundle, struct perf_targets *targets)
{
    struct perf_policy_source source = {NULL, frames.policy, NULL};
    const struct json_value *given = json_get_literal(context->manifest->inputs, "perf");
    if (!judge_path(context, "policy", &source.policy)) {
        return false;
    }
    if (given != NULL && given->kind == JSON_STRING) {
        struct bundle_source where = {arena_copy(context->arena, given->string.bytes, given->string.length), frames.bundle};
        if (!perf_bundle_load(context, where, bundle)) {
            return false;
        }
        source.bundle = bundle;
    }
    return perf_policy_load(context, &source, targets);
}

static int compare_labels(const void *left, const void *right)
{
    return text_compare(((const struct perf_target *)left)->label, ((const struct perf_target *)right)->label);
}

static struct json_value *finding_at(struct judge_context *context, const char *rule, const struct perf_target *target)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "module", json_string(context->arena, target->module));
    json_put_literal(context->arena, finding, "target", json_string(context->arena, target->label));
    json_put_literal(context->arena, finding, "class", json_string(context->arena, target->cost_class));
    return finding;
}

static struct json_value *field_or_null(struct arena *arena, const struct json_value *record, const char *key)
{
    struct json_value *value = json_get_literal(record, key);
    return value != NULL ? value : json_new(arena, JSON_NULL);
}

static struct json_value *summary(struct arena *arena, const struct perf_records *records)
{
    static const char *const keys[] = {"n", "status", "instructions", "libc_bytes"};
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < records->count; i++) {
        struct json_value *item = json_new(arena, JSON_OBJECT);
        for (size_t j = 0; j < sizeof keys / sizeof keys[0]; j++) {
            json_put_literal(arena, item, keys[j], field_or_null(arena, records->items[i], keys[j]));
        }
        json_append(arena, list, item);
    }
    return list;
}

static bool target_metadata(struct judge_context *context, struct target_records *judged)
{
    struct arena *arena = context->arena;
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, entry, "class", json_string(arena, judged->target->cost_class));
    json_put_literal(arena, entry, "records", summary(arena, &judged->records));
    judged->usable = perf_usable(&judged->records);
    judged->exceeded = json_new(arena, JSON_ARRAY);
    if (judged->usable == PERF_USABLE &&
        !perf_exceeded(judge_access(context), judged->target->cost_class, &judged->records, &judged->exceeded)) {
        return false;
    }
    json_put_literal(arena, entry, "exceeded", judged->exceeded);
    if (judged->records.count == 0) {
        return failure_raise(context->failure, "IndexError", text_of("list index out of range"));
    }
    json_put_literal(arena, entry, "cpu", field_or_null(arena, judged->records.items[0], "cpu"));
    json_put(arena, json_get_literal(context->result->metadata, "targets"), judged->target->label, entry);
    return true;
}

static void target_findings(struct judge_context *context, const struct target_records *judged)
{
    struct arena *arena = context->arena;
    if (judged->usable == PERF_RECORD_BAD) {
        struct json_value *finding = finding_at(context, "perf-record-bad", judged->target);
        json_put_literal(arena, finding, "status", perf_status_of(arena, &judged->records));
        json_put_literal(arena, finding, "records", json_integer(arena, (long long)judged->records.count));
        return;
    }
    if (judged->usable == PERF_UNAVAILABLE) {
        struct json_value *finding = finding_at(context, "perf-counter-unavailable", judged->target);
        json_put_literal(arena, finding, "counter", field_or_null(arena, judged->records.items[0], "counter"));
        json_put_literal(arena, finding, "errno", field_or_null(arena, judged->records.items[0], "errno"));
        return;
    }
    static const char *const keys[] = {"counter", "n1", "n2"};
    for (size_t i = 0; i < judged->exceeded->count; i++) {
        struct json_value *finding = finding_at(context, "perf-class-exceeded", judged->target);
        for (size_t j = 0; j < sizeof keys / sizeof keys[0]; j++) {
            json_put_literal(arena, finding, keys[j], json_get_literal(judged->exceeded->items[i], keys[j]));
        }
    }
}

static bool records_path(struct judge_context *context, const struct json_value *name, const char **path)
{
    const char *results = NULL;
    if (!judge_path(context, "results", &results)) {
        return false;
    }
    if (name->kind != JSON_STRING) {
        return pyaccess_raise_typed(judge_access(context), "join() argument must be str, bytes, or os.PathLike object, not '", name,
                                    "'");
    }
    if (memchr(name->string.bytes, '\0', name->string.length) != NULL) {
        return failure_raise(context->failure, "ValueError", text_of("embedded null byte"));
    }
    bool absolute = name->string.length > 0 && name->string.bytes[0] == '/';
    *path = absolute ? arena_copy(context->arena, name->string.bytes, name->string.length) : directory_join(context->arena, results, name->string);
    return true;
}

static bool judge_target(struct judge_context *context, const struct perf_target *target, const struct json_value *outputs)
{
    const struct json_value *name = json_get(outputs, target->label);
    const char *path = NULL;
    struct text data;
    struct target_records judged = {target, {NULL, 0, NULL}, PERF_RECORD_BAD, NULL};
    if (name == NULL || name->kind == JSON_NULL) {
        finding_at(context, "perf-build-failed", target);
        return true;
    }
    if (!records_path(context, name, &path) || !file_read(context->arena, path, &data, context->failure) ||
        !perf_parse_records(judge_access(context), target->label, data, &judged.records) || !target_metadata(context, &judged)) {
        return false;
    }
    if (judged.usable == PERF_UNAVAILABLE && !perf_worker_counts(judge_access(context), &judged.records)) {
        return false;
    }
    target_findings(context, &judged);
    return true;
}

static bool plan_outputs(struct judge_context *context, const struct json_value **outputs)
{
    const char *path = NULL;
    struct json_value *plan = NULL;
    struct json_value *found = NULL;
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &plan) ||
        !pyaccess_key(judge_access(context), plan, "outputs", &found)) {
        return false;
    }
    *outputs = found;
    if (found->kind == JSON_OBJECT) {
        return true;
    }
    return pyaccess_no_attribute(judge_access(context), found, "get");
}

static bool judge_targets(struct judge_context *context, struct perf_targets *targets)
{
    const struct json_value *outputs = NULL;
    if (!plan_outputs(context, &outputs)) {
        return false;
    }
    qsort(targets->items, targets->count, sizeof *targets->items, compare_labels);
    for (size_t i = 0; i < targets->count; i++) {
        if (!judge_target(context, &targets->items[i], outputs)) {
            return false;
        }
    }
    return true;
}

bool perf_targets_judge(struct judge_context *context)
{
    struct perf_frames frames = {POLICY_FRAMES, BUNDLE_FRAMES};
    struct perf_bundle bundle;
    struct perf_targets targets;
    bool not_applicable = false;
    if (!perf_targets_of(context, frames, &bundle, &targets)) {
        return false;
    }
    json_put_literal(context->arena, context->result->metadata, "targets", json_new(context->arena, JSON_OBJECT));
    if (targets.count == 0) {
        judge_finding(context, "no-perf-targets", SEVERITY_INFO);
        return true;
    }
    if (!role_judge_not_applicable(context, TASK_FRAMES, &not_applicable) || not_applicable) {
        return not_applicable;
    }
    return judge_targets(context, &targets);
}
