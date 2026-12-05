#include "perf_policy.h"

#include "buffer.h"
#include "grade_policy.h"
#include "policy.h"
#include "pyrepr.h"

#include <stdlib.h>
#include <string.h>

struct target_list {
    struct arena *arena;
    struct buffer items;
};

static void add_target(struct target_list *list, struct perf_target target)
{
    struct buffer label;
    buffer_start(&label, list->arena);
    buffer_add_string(&label, "//gate-perf:");
    buffer_add_text(&label, target.name);
    buffer_add_string(&label, "_perf");
    target.label = buffer_text(&label);
    buffer_add(&list->items, (const char *)&target, sizeof target);
}

static void module_targets(struct target_list *list, struct text label, const struct json_value *perf)
{
    const struct json_member *sorted = json_sorted_members(list->arena, perf);
    for (size_t i = 0; i < perf->count; i++) {
        const struct json_value *entry = sorted[i].value;
        struct text cost_class = json_get_literal(entry, "class")->string;
        add_target(list, (struct perf_target){.name = sorted[i].key, .module = label, .cost_class = cost_class, .declared = entry});
    }
}

static bool modules_targets(struct judge_context *context, const struct policy_reader *reader, const struct json_value *modules,
                            struct target_list *list)
{
    modules = modules != NULL ? modules : json_new(context->arena, JSON_OBJECT);
    if (modules->kind != JSON_OBJECT) {
        return judge_internal_error(context, text_of("policy: [module]: must be a table of tables"));
    }
    for (size_t i = 0; i < modules->count; i++) {
        const struct json_member *module = &modules->members[i];
        const struct json_value *perf = module->value->kind == JSON_OBJECT ? json_get_literal(module->value, "perf") : NULL;
        if (perf != NULL && !policy_perf_parse(reader, module->key, module->value)) {
            return false;
        }
        if (perf != NULL) {
            module_targets(list, module->key, perf);
        }
    }
    return true;
}

static bool policy_targets(struct judge_context *context, const struct perf_policy_source *source, struct target_list *list)
{
    struct json_value *document = NULL;
    struct grade_policy_source where = {source->policy, source->policy_frames};
    struct policy_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.arena = context->arena;
    reader.failure = context->failure;
    if (!grade_policy_load(context, where, &document) || !regex_compile(context->arena, "[a-z][a-z0-9_]*", &reader.perf_name)) {
        return false;
    }
    reader.modules = json_get_literal(document, "module");
    return modules_targets(context, &reader, json_get_literal(document, "module"), list);
}

static void bundle_targets(struct target_list *list, const struct perf_bundle *bundle)
{
    for (size_t i = 0; bundle != NULL && i < bundle->count; i++) {
        const struct perf_bundle_target *target = &bundle->targets[i];
        char *name = arena_copy(list->arena, target->ident.bytes, target->ident.length);
        for (size_t j = 0; j < target->ident.length; j++) {
            name[j] = name[j] == '-' ? '_' : name[j];
        }
        struct buffer full;
        buffer_start(&full, list->arena);
        buffer_add_string(&full, "bundle_");
        buffer_add_string(&full, name);
        struct text cost_class = text_of(text_is(target->cost_class, "linear") ? "O(n)" : "O(n log n)");
        add_target(list, (struct perf_target){.name = buffer_text(&full), .module = target->module, .cost_class = cost_class, .bundled = target});
    }
}

static int compare_names(const void *left, const void *right)
{
    return text_compare(((const struct perf_target *)left)->name, ((const struct perf_target *)right)->name);
}

static bool unique_names(struct judge_context *context, const struct perf_targets *targets)
{
    struct buffer repeated;
    buffer_start(&repeated, context->arena);
    size_t count = 0;
    for (size_t i = 1; i < targets->count; i++) {
        bool again = text_equal(targets->items[i].name, targets->items[i - 1].name);
        if (again && (count == 0 || !text_equal(targets->items[i].name, targets->items[i - 2].name))) {
            buffer_add_string(&repeated, count++ > 0 ? ", " : "");
            pyrepr_text(&repeated, targets->items[i].name);
        }
    }
    if (count == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "policy: perf target names must be unique: [");
    buffer_add_text(&message, buffer_text(&repeated));
    buffer_add_byte(&message, ']');
    return judge_internal_error(context, buffer_text(&message));
}

bool perf_policy_load(struct judge_context *context, const struct perf_policy_source *source, struct perf_targets *targets)
{
    struct target_list list = {context->arena, {NULL, NULL, 0, 0}};
    buffer_start(&list.items, context->arena);
    if (!policy_targets(context, source, &list)) {
        return false;
    }
    bundle_targets(&list, source->bundle);
    targets->items = (struct perf_target *)(void *)list.items.bytes;
    targets->count = list.items.length / sizeof *targets->items;
    if (targets->count > 1) {
        qsort(targets->items, targets->count, sizeof *targets->items, compare_names);
    }
    return unique_names(context, targets);
}
