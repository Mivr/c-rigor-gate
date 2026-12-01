#include "mutants_judge.h"

#include "buffer.h"
#include "pyset.h"
#include "pyvalue.h"

static bool refuse_element(struct judge_context *context, size_t index, size_t length)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "dictionary update sequence element #");
    buffer_add_unsigned(&message, index);
    buffer_add_string(&message, " has length ");
    buffer_add_unsigned(&message, length);
    buffer_add_string(&message, "; 2 is required");
    return failure_raise(context->failure, "ValueError", buffer_text(&message));
}

static bool refuse_item(struct judge_context *context, size_t index)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "cannot convert dictionary update sequence element #");
    buffer_add_unsigned(&message, index);
    buffer_add_string(&message, " to a sequence");
    return failure_raise(context->failure, "TypeError", buffer_text(&message));
}

static void put_entry(struct module_plan *plan, struct json_value *key, struct json_value *value)
{
    json_append(plan->context->arena, plan->tier_keys, key);
    if (key->kind == JSON_STRING) {
        json_set(plan->context->arena, plan->context->result->metadata, key->string, value);
    }
}

static bool put_pairs(struct module_plan *plan, const struct json_value *tier)
{
    struct pyaccess access = judge_access(plan->context);
    const struct json_value *pairs = NULL;
    if (!pyaccess_items(access, tier, &pairs)) {
        return false;
    }
    for (size_t i = 0; i < pairs->count; i++) {
        const struct json_value *pair = pairs->items[i];
        if (pair->kind != JSON_ARRAY && pair->kind != JSON_STRING && pair->kind != JSON_OBJECT) {
            return refuse_item(plan->context, i);
        }
        pyaccess_items(access, pair, &pair);
        if (pair->count != 2) {
            return refuse_element(plan->context, i, pair->count);
        }
        if (!pyvalue_hashable(access, pair->items[0])) {
            return false;
        }
        put_entry(plan, pair->items[0], pair->items[1]);
    }
    return true;
}

bool mutants_put_tier(struct module_plan *plan)
{
    struct json_value *tier = NULL;
    if (!pyaccess_key(judge_access(plan->context), plan->document, "tier", &tier)) {
        return false;
    }
    if (tier->kind != JSON_OBJECT) {
        return put_pairs(plan, tier);
    }
    for (size_t i = 0; i < tier->count; i++) {
        put_entry(plan, json_string(plan->context->arena, tier->members[i].key), tier->members[i].value);
    }
    return true;
}

static bool has_odd_key(const struct json_value *keys)
{
    for (size_t i = 0; i < keys->count; i++) {
        if (keys->items[i]->kind != JSON_STRING) {
            return true;
        }
    }
    return false;
}

static bool refuse_keys(struct module_plan *plan)
{
    struct arena *arena = plan->context->arena;
    const struct json_value *metadata = plan->context->result->metadata;
    struct pyset known;
    pyset_build(arena, plan->tier_keys->items, plan->tier_keys->count, &known);
    for (size_t i = 0; i < metadata->count; i++) {
        struct json_value *key = json_string(arena, metadata->members[i].key);
        if (!pyset_has(&known, key)) {
            json_append(arena, plan->tier_keys, key);
        }
    }
    struct pyset keys = pyset_distinct(arena, plan->tier_keys->items, plan->tier_keys->count);
    return pyvalue_sort(judge_access(plan->context), keys.items, keys.count);
}

bool mutants_finish(struct module_plan *plan)
{
    struct judge_context *context = plan->context;
    struct gate_result bare = {context->result->gate, context->result->findings, json_new(context->arena, JSON_OBJECT)};
    struct text ignored;
    if (!has_odd_key(plan->tier_keys)) {
        return true;
    }
    return result_bytes(context->arena, &bare, &ignored, context->failure) && refuse_keys(plan);
}
