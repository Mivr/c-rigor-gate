#include "mutants_witness.h"

#include "pyvalue.h"

static const char *const redacted_fields[] = {"original", "replacement"};
static const char *const redacted_survivor[] = {"replacement"};
static const char *const redacted_summary[] = {"survivors"};

bool witness_renamed(struct judge_context *context, const struct json_value *item, struct json_value *findings)
{
    struct pyaccess access = judge_access(context);
    struct json_value *rule = NULL;
    if (!pyaccess_key(access, item, "rule", &rule) || !pyvalue_hashable(access, rule)) {
        return false;
    }
    struct json_value *copy = json_copy_without(access.arena, item, redacted_fields, sizeof redacted_fields / sizeof redacted_fields[0]);
    if (json_is_string(rule, "survived-mutant")) {
        json_set_literal(access.arena, copy, "rule", json_literal(access.arena, "witness-survived-mutant"));
    }
    json_append(access.arena, findings, copy);
    return true;
}

bool witness_redacted(struct judge_context *context, const struct json_value *summary, struct json_value **redacted)
{
    struct pyaccess access = judge_access(context);
    struct json_value *survivors = NULL;
    const struct json_value *items = NULL;
    struct json_value *list = json_new(access.arena, JSON_ARRAY);
    if (!pyaccess_key(access, summary, "survivors", &survivors) || !pyaccess_items(access, survivors, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (items->items[i]->kind != JSON_OBJECT) {
            return pyaccess_no_attribute(access, items->items[i], "items");
        }
        json_append(access.arena, list, json_copy_without(access.arena, items->items[i], redacted_survivor, 1));
    }
    *redacted = json_copy_without(access.arena, summary, redacted_summary, 1);
    json_put_literal(access.arena, *redacted, "survivors", list);
    return true;
}

static bool get_key(struct pyaccess access, const struct json_value *object, const char *key, struct json_value **value)
{
    if (object->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(access, object, "get");
    }
    *value = json_get_literal(object, key);
    return true;
}

static bool head_summaries(struct witness_plan *plan, const struct json_value **metadata, const struct json_value **summaries)
{
    struct pyaccess access = judge_access(plan->base.context);
    struct json_value *value = NULL;
    struct json_value *modules = NULL;
    *summaries = NULL;
    if (plan->head == NULL) {
        return true;
    }
    if (!pyaccess_key(access, plan->head, "metadata", &value) || !get_key(access, value, "modules", &modules)) {
        return false;
    }
    *metadata = value;
    *summaries = modules != NULL && modules->kind == JSON_OBJECT ? modules : NULL;
    return true;
}

static bool stands_in(const struct witness_plan *plan, const struct json_value *metadata, const struct json_value *summaries)
{
    const struct json_value *used = summaries != NULL ? json_get_literal(metadata, "approvals_used") : NULL;
    bool stands = used != NULL && used->kind == JSON_ARRAY && used->count == 0;
    for (size_t i = 0; stands && i < plan->base.modules.count; i++) {
        stands = json_get(summaries, plan->base.modules.items[i].label) != NULL;
    }
    return stands;
}

static struct text_set module_labels(const struct witness_plan *plan)
{
    const struct planned_modules *modules = &plan->base.modules;
    struct text_set labels = {arena_allocate(plan->base.context->arena, (modules->count + 1) * sizeof *labels.items), modules->count};
    for (size_t i = 0; i < modules->count; i++) {
        labels.items[i] = modules->items[i].label;
    }
    return labels;
}

static bool reused_findings(struct witness_plan *plan)
{
    struct judge_context *context = plan->base.context;
    struct json_value *found = NULL;
    const struct json_value *items = NULL;
    struct text_set labels = module_labels(plan);
    if (!pyaccess_key(judge_access(context), plan->head, "findings", &found) || !pyaccess_items(judge_access(context), found, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *module = NULL;
        if (!get_key(judge_access(context), items->items[i], "module", &module)) {
            return false;
        }
        bool named = module != NULL && module->kind == JSON_STRING && text_set_has(&labels, module->string);
        if (named && !witness_renamed(context, items->items[i], context->result->findings)) {
            return false;
        }
    }
    return true;
}

static bool reuse_head(struct witness_plan *plan, const struct json_value *summaries)
{
    struct judge_context *context = plan->base.context;
    struct json_value *modules = json_new(context->arena, JSON_OBJECT);
    if (!reused_findings(plan)) {
        return false;
    }
    for (size_t i = 0; i < plan->base.modules.count; i++) {
        struct text label = plan->base.modules.items[i].label;
        struct json_value *redacted = NULL;
        if (!witness_redacted(context, json_get(summaries, label), &redacted)) {
            return false;
        }
        json_put(context->arena, modules, label, redacted);
    }
    judge_finding(context, "witness-equals-head", SEVERITY_INFO);
    witness_put(plan, "modules", modules);
    witness_put(plan, "executed_actions", json_integer(context->arena, 0));
    witness_put(plan, "cached_actions", json_integer(context->arena, 0));
    witness_put(plan, "equals_head", json_boolean(context->arena, true));
    plan->base.modules.count = 0;
    return true;
}

static void skip_module(struct witness_plan *plan, struct text label, struct json_value *skipped)
{
    struct judge_context *context = plan->base.context;
    struct json_value *finding = judge_finding(context, "witness-module-equals-head", SEVERITY_INFO);
    json_put_literal(context->arena, finding, "module", json_string(context->arena, label));
    json_put_literal(context->arena, finding, "judged_by", json_literal(context->arena, "mutants"));
    json_append(context->arena, skipped, json_string(context->arena, label));
}

static struct json_value *skip_modules(struct witness_plan *plan, const struct text_set *same, const struct json_value *summaries)
{
    struct planned_modules *modules = &plan->base.modules;
    struct json_value *skipped = json_new(plan->base.context->arena, JSON_ARRAY);
    size_t kept = 0;
    for (size_t i = 0; i < modules->count; i++) {
        if (text_set_has(same, modules->items[i].label) && json_get(summaries, modules->items[i].label) != NULL) {
            skip_module(plan, modules->items[i].label, skipped);
        } else {
            modules->items[kept++] = modules->items[i];
        }
    }
    modules->count = kept;
    return skipped;
}

static bool skip_same(struct witness_plan *plan)
{
    const struct json_value *metadata = NULL;
    const struct json_value *summaries = NULL;
    struct text_set same;
    if (!witness_same(plan, &same) || !head_summaries(plan, &metadata, &summaries)) {
        return false;
    }
    witness_put(plan, "equals_head", json_boolean(plan->base.context->arena, false));
    witness_put(plan, "equal_to_head", skip_modules(plan, &same, summaries));
    return true;
}

bool witness_compare_head(struct witness_plan *plan)
{
    struct json_value *equals = NULL;
    const struct json_value *metadata = NULL;
    const struct json_value *summaries = NULL;
    if (!pyaccess_key(judge_access(plan->base.context), plan->base.document, "equals_head", &equals)) {
        return false;
    }
    if (json_is_truthy(equals)) {
        if (!head_summaries(plan, &metadata, &summaries)) {
            return false;
        }
        if (stands_in(plan, metadata, summaries)) {
            return reuse_head(plan, summaries);
        }
    }
    return skip_same(plan);
}
