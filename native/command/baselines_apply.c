#include "baselines_apply.h"

#include "baseline_approvals.h"
#include "baselines_judge.h"
#include "baselines_snapshot.h"
#include "pyvalue.h"
#include "text_set.h"

#include <string.h>

struct application {
    struct judge_context *context;
    const struct baseline_grade *grade;
    struct gate_result *result;
    struct named_versions named;
    bool conflict;
};

static bool load_signed(const struct application *application, const struct baseline_versions *versions, struct baseline_judging *judging)
{
    struct judge_context *context = application->context;
    const struct baseline_grade *grade = application->grade;
    struct approval_set approvals;
    if (application->conflict || versions->count == 0 || grade->approvals == NULL || grade->head.length == 0) {
        return true;
    }
    if (!approvals_load_resolved(context, grade->resolved, &approvals)) {
        return false;
    }
    struct signed_version *signed_by = arena_allocate(context->arena, versions->count * sizeof *signed_by);
    for (size_t i = 0; i < versions->count; i++) {
        struct text scope = baselines_version_scope(context->arena, grade->product, judging->check, versions->items[i].digest);
        const struct approval *approval = approvals_covering(&approvals, baselines_approval_kind, scope);
        if (approval != NULL) {
            signed_by[judging->version_count++] = (struct signed_version){approval, &versions->items[i].entries};
        }
    }
    judging->versions = signed_by;
    return true;
}

static struct json_value *named_digests(struct arena *arena, const struct named_versions *named)
{
    struct json_value *versions = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < named->count; i++) {
        if (i == 0 || !text_equal(named->items[i - 1].digest, named->items[i].digest)) {
            json_append(arena, versions, json_string(arena, named->items[i].digest));
        }
    }
    return versions;
}

static struct json_value *named_stems(struct arena *arena, const struct named_versions *named)
{
    struct json_value *stems = json_new(arena, JSON_ARRAY);
    struct text *sorted = arena_allocate(arena, (named->count + 1) * sizeof *sorted);
    for (size_t i = 0; i < named->count; i++) {
        sorted[i] = named->items[i].stem;
    }
    text_sort(sorted, named->count);
    for (size_t i = 0; i < named->count; i++) {
        json_append(arena, stems, json_string(arena, sorted[i]));
    }
    return stems;
}

static void add_conflict(const struct application *application, struct json_value *findings)
{
    struct arena *arena = application->context->arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "rule", json_literal(arena, "baseline-version-conflict"));
    json_put_literal(arena, finding, "severity", json_literal(arena, "error"));
    json_put_literal(arena, finding, "check", json_string(arena, application->result->gate));
    json_put_literal(arena, finding, "versions", named_digests(arena, &application->named));
    json_put_literal(arena, finding, "approvals", named_stems(arena, &application->named));
    json_append(arena, findings, finding);
}

static bool add_stems(struct judge_context *context, const struct json_value *earlier, struct approval_stems *used)
{
    const struct json_value *items = NULL;
    if (earlier == NULL) {
        return true;
    }
    if (!pyvalue_hashable_items(judge_access(context), earlier, &items)) {
        return false;
    }
    struct approval_stems joined;
    approvals_stems_start(context->arena, &joined, items->count + used->count);
    for (size_t i = 0; i < items->count; i++) {
        joined.items[joined.count++] = items->items[i];
    }
    for (size_t i = 0; i < used->count; i++) {
        joined.items[joined.count++] = used->items[i];
    }
    *used = joined;
    return true;
}

static bool set_metadata(const struct application *application, struct json_value *counts, struct approval_stems *used)
{
    struct judge_context *context = application->context;
    struct json_value *metadata = json_new(context->arena, JSON_OBJECT);
    struct json_value *earlier = json_get_literal(application->result->metadata, "approvals_used");
    struct json_value *stems = earlier;
    if (used->count > 0 && (!add_stems(context, earlier, used) || !approvals_sorted_stems(context, used, &stems))) {
        return false;
    }
    for (size_t i = 0; i < application->result->metadata->count; i++) {
        const struct json_member *member = &application->result->metadata->members[i];
        if (!text_is(member->key, "baseline") && !text_is(member->key, "approvals_used")) {
            json_put(context->arena, metadata, member->key, member->value);
        }
    }
    json_put_literal(context->arena, metadata, "baseline", counts);
    if (stems != NULL) {
        json_put_literal(context->arena, metadata, "approvals_used", stems);
    }
    application->result->metadata = metadata;
    return true;
}

static bool judge_with(const struct application *application, const struct baseline_versions *versions)
{
    struct judge_context *context = application->context;
    struct approval_stems used;
    struct json_value *counts = NULL;
    approvals_stems_start(context->arena, &used, versions->listed.count);
    struct baseline_judging judging = {.context = context, .out = json_new(context->arena, JSON_ARRAY),
                                       .check = application->result->gate, .listed = &versions->listed, .used = &used};
    if (!load_signed(application, versions, &judging) || !baselines_judge(&judging, application->result->findings, &counts) ||
        !set_metadata(application, counts, &used)) {
        return false;
    }
    if (application->conflict) {
        add_conflict(application, judging.out);
    }
    application->result->findings = judging.out;
    return true;
}

bool baselines_apply(struct judge_context *context, const struct baseline_grade *grade, struct gate_result *result)
{
    struct application application = {context, grade, result, {NULL, 0}, false};
    struct pyaccess access = judge_access(context);
    struct baseline_versions versions;
    if (grade->baselines == NULL || !baselines_is_check(result->gate)) {
        return true;
    }
    struct text prefix = baselines_version_scope(context->arena, grade->product, result->gate, text_of(""));
    if (!baseline_approvals_versions(access, grade->approvals, prefix, &application.named) ||
        !baselines_load(access, grade->baselines, result->gate, &versions)) {
        return false;
    }
    application.conflict = baseline_approvals_conflict(&application.named);
    return (!versions.present && !application.conflict) || judge_with(&application, &versions);
}
