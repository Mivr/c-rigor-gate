#include "tests_gate.h"

#include "role_judge.h"

#include <stdlib.h>

struct indexed_record {
    const struct test_record *record;
    size_t position;
};

struct record_group {
    struct text test_id;
    const struct indexed_record *first;
    size_t count;
};

static int compare_records(const void *left, const void *right)
{
    const struct indexed_record *first = left;
    const struct indexed_record *second = right;
    int order = text_compare(first->record->test_id, second->record->test_id);
    if (order != 0) {
        return order;
    }
    return first->position < second->position ? -1 : first->position > second->position ? 1 : 0;
}

static struct indexed_record *sorted_records(struct arena *arena, const struct test_records *records)
{
    struct indexed_record *sorted = arena_allocate(arena, (records->count + 1) * sizeof *sorted);
    for (size_t i = 0; i < records->count; i++) {
        sorted[i].record = &records->items[i];
        sorted[i].position = i;
    }
    qsort(sorted, records->count, sizeof *sorted, compare_records);
    return sorted;
}

static struct json_value *id_finding(struct judge_context *context, const char *rule, enum severity severity, struct text test_id)
{
    struct json_value *finding = judge_finding(context, rule, severity);
    json_put_literal(context->arena, finding, "id", json_string(context->arena, test_id));
    return finding;
}

static void expected_findings(struct judge_context *context, const struct record_group *group, bool judge_status)
{
    struct arena *arena = context->arena;
    if (group->count == 0) {
        id_finding(context, "missing-test", SEVERITY_ERROR, group->test_id);
        return;
    }
    if (group->count > 1) {
        id_finding(context, "duplicate-test", SEVERITY_ERROR, group->test_id);
        return;
    }
    const struct test_record *record = group->first->record;
    if (!judge_status) {
        return;
    }
    if (!text_is(record->status, "pass")) {
        struct json_value *finding = id_finding(context, "test-not-pass", SEVERITY_ERROR, group->test_id);
        json_put_literal(arena, finding, "status", json_string(arena, record->status));
    }
    if (json_number_equals(record->asserts, 0)) {
        json_put_literal(arena, id_finding(context, "no-assertions", SEVERITY_ERROR, group->test_id), "asserts", json_integer(arena, 0));
    }
}

static void unexpected_findings(struct judge_context *context, const struct record_group *group, bool judge_status)
{
    struct arena *arena = context->arena;
    const struct test_record *record = group->first->record;
    if (group->count > 1) {
        id_finding(context, "duplicate-test", SEVERITY_ERROR, group->test_id);
    } else if (!judge_status) {
        struct json_value *finding = id_finding(context, "unexpected-test", SEVERITY_INFO, group->test_id);
        json_put_literal(arena, finding, "status", json_string(arena, record->status));
    } else if (text_is(record->status, "fail")) {
        id_finding(context, "unexpected-failing-test", SEVERITY_ERROR, group->test_id);
    } else {
        id_finding(context, "unexpected-test", SEVERITY_INFO, group->test_id);
    }
}

static size_t group_at(const struct indexed_record *sorted, size_t count, size_t start, struct record_group *group)
{
    size_t end = start;
    while (end < count && text_equal(sorted[end].record->test_id, sorted[start].record->test_id)) {
        end++;
    }
    group->test_id = sorted[start].record->test_id;
    group->first = &sorted[start];
    group->count = end - start;
    return end;
}

static void judge_records(struct judge_context *context, const struct tests_inputs *inputs, const struct test_records *records)
{
    const struct indexed_record *sorted = sorted_records(context->arena, records);
    struct text_set seen = {arena_allocate(context->arena, (records->count + 1) * sizeof(struct text)), 0};
    size_t start = 0;
    while (start < records->count) {
        struct record_group group;
        start = group_at(sorted, records->count, start, &group);
        seen.items[seen.count++] = group.test_id;
        if (text_set_has(inputs->expected, group.test_id)) {
            expected_findings(context, &group, !inputs->presence_only);
        } else {
            unexpected_findings(context, &group, !inputs->presence_only);
        }
    }
    for (size_t i = 0; i < inputs->expected->count; i++) {
        struct record_group missing = {inputs->expected->items[i], NULL, 0};
        if (!text_set_has(&seen, missing.test_id)) {
            expected_findings(context, &missing, !inputs->presence_only);
        }
    }
}

static bool judge_removals(struct judge_context *context, const struct tests_inputs *inputs, struct approval_stems *used)
{
    if (inputs->previous == NULL) {
        return true;
    }
    struct text_set removed = text_set_minus(context->arena, inputs->previous, inputs->expected);
    approvals_stems_start(context->arena, used, removed.count);
    for (size_t i = 0; i < removed.count; i++) {
        const struct approval *approval = approvals_covering(inputs->approvals, "test-removal", removed.items[i]);
        if (approval == NULL) {
            id_finding(context, "test-removed", SEVERITY_ERROR, removed.items[i]);
        } else if (!approvals_use(context, used, approval)) {
            return false;
        }
    }
    return true;
}

static void add_problems(struct judge_context *context, const struct tests_inputs *inputs)
{
    const struct json_value *problems = inputs->approvals->problems;
    for (size_t i = 0; i < problems->count; i++) {
        json_append(context->arena, context->result->findings, problems->items[i]);
    }
    if (inputs->expected->count == 0) {
        judge_finding(context, "expected-empty", SEVERITY_ERROR);
    }
    if (inputs->files->count == 0) {
        judge_finding(context, "no-results", SEVERITY_ERROR);
    }
    for (size_t i = 0; i < inputs->files->count; i++) {
        const struct json_value *found = inputs->files->items[i].problems;
        for (size_t j = 0; j < found->count; j++) {
            json_append(context->arena, context->result->findings, found->items[j]);
        }
    }
}

static void put_metadata(struct judge_context *context, const struct tests_inputs *inputs, struct json_value *used)
{
    struct arena *arena = context->arena;
    struct json_value *metadata = context->result->metadata;
    struct json_value *names = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < inputs->files->count; i++) {
        json_append(arena, names, json_string(arena, inputs->files->items[i].name));
    }
    json_put_literal(arena, metadata, "result_files", names);
    json_put_literal(arena, metadata, "expected_count", json_integer(arena, (long long)inputs->expected->count));
    json_put_literal(arena, metadata, "approvals_used", used);
    if (inputs->presence_only) {
        json_put_literal(arena, metadata, "statuses_judged", json_boolean(arena, false));
    }
}

bool tests_gate_judge(struct judge_context *context, const struct tests_inputs *inputs)
{
    struct approval_stems used = {NULL, 0};
    struct json_value *sorted_used = NULL;
    struct test_records records = results_flatten(context->arena, inputs->files);
    add_problems(context, inputs);
    judge_records(context, inputs, &records);
    if (!judge_removals(context, inputs, &used) || !approvals_sorted_stems(context, &used, &sorted_used)) {
        return false;
    }
    put_metadata(context, inputs, sorted_used);
    return true;
}

bool tests_gate_load_approvals(struct judge_context *context, struct approval_set *approvals)
{
    const char *path = NULL;
    return judge_path(context, "approvals", &path) && approvals_load_resolved(context, path, approvals);
}

bool tests_gate_presence_only(struct judge_context *context, size_t extra_frames, bool *presence_only)
{
    struct text role = {"", 0};
    bool known = role_judge_role(context, extra_frames, &role);
    *presence_only = text_is(role, "test-author");
    return known;
}
