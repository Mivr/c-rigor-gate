#include "mutants_gate.h"

#include "buffer.h"
#include "grade_policy.h"

#include <stdlib.h>

static bool bad_index(struct judge_context *context, const char *why)
{
    return failure_raise(context->failure, "IndexError", text_of(why));
}

bool mutants_module_at(struct judge_context *context, const struct planned_modules *modules, const struct json_value *index,
                       const struct planned_module **module)
{
    long long place = index->kind == JSON_TRUE ? 1 : index->integer;
    long long count = (long long)modules->count;
    if (index->kind != JSON_INTEGER && index->kind != JSON_TRUE && index->kind != JSON_FALSE) {
        return pyaccess_raise_typed(judge_access(context), "list indices must be integers or slices, not ", index, "");
    }
    if (index->digits.length > 0) {
        return bad_index(context, "cannot fit 'int' into an index-sized integer");
    }
    place += place < 0 ? count : 0;
    if (place < 0 || place >= count) {
        return bad_index(context, "list index out of range");
    }
    *module = &modules->items[place];
    return true;
}

static void add_module_text(struct buffer *policy, const struct planned_module *module)
{
    buffer_add_string(policy, "[module.\"");
    buffer_add_text(policy, module->target);
    buffer_add_string(policy, "\"]\n");
    for (size_t i = 0; i < module->perf_count; i++) {
        buffer_add_string(policy, "[module.\"");
        buffer_add_text(policy, module->target);
        buffer_add_string(policy, "\".perf.\"");
        buffer_add_text(policy, module->perf[i].target);
        buffer_add_string(policy, "\"]\nclass = \"");
        buffer_add_text(policy, module->perf[i].cost_class);
        buffer_add_string(policy, "\"\n");
    }
}

static int compare_modules(const void *left, const void *right)
{
    return text_compare(((const struct planned_module *)left)->target, ((const struct planned_module *)right)->target);
}

static bool parse_policy(struct judge_context *context, struct text policy)
{
    struct toml_input input = {policy, 0};
    struct toml_wrap wrap = {"policy", " is not valid TOML: ", false};
    struct json_value *document = NULL;
    return grade_policy_toml(context, &wrap, input, &document);
}

bool mutants_built_policy(struct judge_context *context, const struct gate_inputs *inputs, struct planned_modules *built)
{
    const struct json_value *indexes = NULL;
    struct buffer policy;
    buffer_start(&policy, context->arena);
    if (!pyaccess_items(judge_access(context), inputs->built, &indexes)) {
        return false;
    }
    built->items = arena_allocate(context->arena, (indexes->count + 1) * sizeof *built->items);
    for (built->count = 0; built->count < indexes->count; built->count++) {
        const struct planned_module *module = NULL;
        if (!mutants_module_at(context, inputs->modules, indexes->items[built->count], &module)) {
            return false;
        }
        built->items[built->count] = *module;
        buffer_add_string(&policy, built->count > 0 ? "\n" : "");
        add_module_text(&policy, module);
    }
    qsort(built->items, built->count, sizeof *built->items, compare_modules);
    return parse_policy(context, buffer_text(&policy));
}
