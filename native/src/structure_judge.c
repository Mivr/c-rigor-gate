#include "structure_judge.h"

#include "pyvalue.h"
#include "structure_decide.h"

struct built_set {
    struct text_set strings;
    const struct json_value **others;
    size_t other_count;
};

static struct text_set string_items(struct arena *arena, const struct json_value *items)
{
    struct text_set strings = {arena_allocate(arena, (items->count + 1) * sizeof *strings.items), 0};
    for (size_t i = 0; i < items->count; i++) {
        if (items->items[i]->kind == JSON_STRING) {
            strings.items[strings.count++] = items->items[i]->string;
        }
    }
    text_sort(strings.items, strings.count);
    return strings;
}

static bool policy_without_facts(struct judge_context *context, const struct json_value *plan, const struct text_set *listed)
{
    struct json_value *every = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(judge_access(context), plan, "every", &every) || !pyvalue_hashable_items(judge_access(context), every, &items)) {
        return false;
    }
    struct text_set known = string_items(context->arena, items);
    for (size_t i = 0; i < listed->count; i++) {
        if (!text_set_has(&known, listed->items[i])) {
            struct json_value *finding = judge_finding(context, "policy-module-without-facts", SEVERITY_ERROR);
            json_put_literal(context->arena, finding, "module", json_string(context->arena, listed->items[i]));
        }
    }
    return true;
}

static bool read_built(struct judge_context *context, const struct json_value *plan, struct built_set *set)
{
    struct json_value *built = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(judge_access(context), plan, "built", &built) || !pyvalue_hashable_items(judge_access(context), built, &items)) {
        return false;
    }
    set->strings = string_items(context->arena, items);
    set->others = arena_allocate(context->arena, (items->count + 1) * sizeof *set->others);
    set->other_count = 0;
    for (size_t i = 0; i < items->count; i++) {
        if (items->items[i]->kind != JSON_STRING) {
            set->others[set->other_count++] = items->items[i];
        }
    }
    return true;
}

static bool in_built(const struct built_set *set, const struct json_value *label)
{
    if (label->kind == JSON_STRING) {
        return text_set_has(&set->strings, label->string);
    }
    for (size_t i = 0; i < set->other_count; i++) {
        if (pyvalue_equal(set->others[i], label)) {
            return true;
        }
    }
    return false;
}

static void failed_findings(struct judge_context *context, const struct json_value *items, const bool *failed)
{
    for (size_t i = 0; i < items->count; i++) {
        if (failed[i]) {
            json_put_literal(context->arena, judge_finding(context, "structure-build-failed", SEVERITY_ERROR), "module", items->items[i]);
        }
    }
}

static bool built_labels(struct judge_context *context, const struct json_value *plan, const struct json_value *modules, struct structure_labels *built)
{
    struct built_set set;
    const struct json_value *items = NULL;
    if (!pyaccess_items(judge_access(context), modules, &items)) {
        return false;
    }
    built->items = arena_allocate(context->arena, (items->count + 1) * sizeof *built->items);
    built->count = 0;
    bool *failed = arena_allocate(context->arena, (items->count + 1) * sizeof *failed);
    for (size_t i = 0; i < items->count; i++) {
        if ((i == 0 && !read_built(context, plan, &set)) || !pyvalue_hashable(judge_access(context), items->items[i])) {
            return false;
        }
        failed[i] = !in_built(&set, items->items[i]);
        built->items[built->count] = items->items[i];
        built->count += failed[i] ? 0 : 1;
    }
    failed_findings(context, items, failed);
    return true;
}

bool structure_report(struct judge_context *context, const char *directory, const struct structure_policy *policy)
{
    struct structure_set set;
    if (!structure_load_directory(context->arena, directory, &set, context->failure)) {
        return false;
    }
    struct structure_model *model = arena_allocate(context->arena, sizeof *model);
    model->context = context;
    model->arena = context->arena;
    if (!structure_decide(model, &set, policy)) {
        return false;
    }
    context->result->metadata = structure_metadata(model);
    return true;
}

static bool judge_built(struct judge_context *context, const struct structure_labels *built, const struct text_set *allow)
{
    struct structure_policy policy = {{NULL, 0}, {NULL, 0}, {NULL, 0}, {"", 0}, NULL};
    const char *path = NULL;
    if (!structure_generated_policy(context, built, allow, &policy.listed) || !judge_path(context, "structure", &path) ||
        !structure_grade_callbacks(context, &policy.callbacks)) {
        return false;
    }
    policy.allow_unions = text_set_meet(context->arena, allow, &policy.listed);
    return structure_report(context, path, &policy);
}

static void empty_metadata(struct judge_context *context)
{
    json_put_literal(context->arena, context->result->metadata, "modules", json_new(context->arena, JSON_OBJECT));
}

static bool read_plan(struct judge_context *context, struct json_value **plan, struct text_set *allow, struct json_value **modules)
{
    const char *path = NULL;
    struct text_set listed;
    return judge_path(context, "plan", &path) && judge_read_json(context, path, plan) && structure_grade_policy(context, &listed, allow) &&
           policy_without_facts(context, *plan, &listed) && structure_header_findings(context, *plan) &&
           pyaccess_key(judge_access(context), *plan, "modules", modules);
}

bool structure_judge(struct judge_context *context)
{
    struct json_value *plan = NULL;
    struct json_value *modules = NULL;
    struct text_set allow;
    struct structure_labels built;
    if (!read_plan(context, &plan, &allow, &modules)) {
        return false;
    }
    if (!json_is_truthy(modules)) {
        judge_finding(context, "no-structure-modules", SEVERITY_ERROR);
        empty_metadata(context);
        return true;
    }
    if (!built_labels(context, plan, modules, &built)) {
        return false;
    }
    if (built.count == 0) {
        empty_metadata(context);
        return true;
    }
    return judge_built(context, &built, &allow);
}
