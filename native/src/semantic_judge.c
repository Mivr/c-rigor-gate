#include "semantic_judge.h"

#include "semantic_unit.h"
#include "third_party.h"

static bool target_findings(struct judge_context *context, const struct facts *item, const struct policy *policy, long long *units)
{
    struct unit_scope *scope = arena_allocate(context->arena, sizeof *scope);
    struct unit_scope first = {context, item, NULL, policy_module_find(policy, item->label), policy};
    *scope = first;
    for (size_t j = 0; j < item->unit_count; j++) {
        scope->unit = &item->units[j];
        *units += 1;
        if (!semantic_unit_findings(scope)) {
            return false;
        }
    }
    return true;
}

static bool load_inputs(struct judge_context *context, struct facts_inputs *inputs)
{
    struct arena *arena = context->arena;
    const char *facts = NULL;
    const char *policy = NULL;
    const char *third = NULL;
    return judge_path(context, "facts", &facts) && facts_load_directory(arena, facts, &inputs->facts, context->failure) &&
           judge_path(context, "policy", &policy) && policy_load(arena, policy, &inputs->policy, context->failure) &&
           judge_path(context, "third_party", &third) && third_party_load(arena, third, &inputs->third, context->failure);
}

bool semantic_decide(struct judge_context *context, const struct facts_inputs *inputs)
{
    struct facts_split split;
    third_party_split(context, &inputs->facts, &inputs->third, &split);
    long long *units = arena_allocate(context->arena, sizeof *units);
    *units = 0;
    for (size_t i = 0; i < split.products.count; i++) {
        if (!target_findings(context, split.products.items[i], &inputs->policy, units)) {
            return false;
        }
    }
    struct json_value *metadata = context->result->metadata;
    json_put_literal(context->arena, metadata, "targets", json_integer(context->arena, (long long)split.products.count));
    json_put_literal(context->arena, metadata, "units", json_integer(context->arena, *units));
    return true;
}

bool semantic_judge(struct judge_context *context)
{
    struct facts_inputs *inputs = arena_allocate(context->arena, sizeof *inputs);
    return load_inputs(context, inputs) && semantic_decide(context, inputs);
}
