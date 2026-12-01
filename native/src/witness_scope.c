#include "witness_scope.h"

#include "buffer.h"
#include "grade_policy.h"
#include "perf_bundle.h"
#include "pyrepr.h"
#include "repo_path.h"
#include "text_set.h"

#include <stdlib.h>

static bool compile_globs(struct judge_context *context, const struct text *patterns, size_t count, struct glob_list *globs)
{
    globs->globs = arena_allocate(context->arena, (count + 1) * sizeof *globs->globs);
    globs->count = count;
    for (size_t i = 0; i < count; i++) {
        if (!glob_compile(context->arena, patterns[i], &globs->globs[i], context->failure)) {
            return false;
        }
    }
    return true;
}

static bool impl_globs(struct judge_context *context, struct text label, const struct json_value *value, struct glob_list *globs)
{
    if (value->kind != JSON_ARRAY || value->count == 0) {
        return judge_module_error(context, label, ": impl must be a non-empty list of globs");
    }
    struct text *patterns = arena_allocate(context->arena, (value->count + 1) * sizeof *patterns);
    for (size_t i = 0; i < value->count; i++) {
        if (value->items[i]->kind != JSON_STRING) {
            return judge_module_error(context, label, ": impl must hold only strings");
        }
        patterns[i] = value->items[i]->string;
    }
    struct text_set unique;
    if (!text_set_build(context->arena, patterns, value->count, &unique)) {
        return judge_module_error(context, label, ": duplicate impl globs");
    }
    return compile_globs(context, patterns, value->count, globs);
}

static int compare_entries(const void *left, const void *right)
{
    return text_compare(((const struct impl_entry *)left)->label, ((const struct impl_entry *)right)->label);
}

static bool impl_entry_of(struct judge_context *context, const struct regex *label, const struct json_member *module,
                          struct impl_entry *entry)
{
    if (!regex_fullmatch(label, module->key)) {
        return judge_error_value(context, "policy: bad module label ", json_string(context->arena, module->key));
    }
    entry->label = module->key;
    return impl_globs(context, module->key, json_get_literal(module->value, "impl"), &entry->globs);
}

bool witness_impl_map(struct judge_context *context, const struct json_value *document, struct impl_map *map)
{
    const struct json_value *tables = NULL;
    struct regex label;
    if (!grade_policy_module_tables(context, document, &tables) || !bundle_label_pattern(context->arena, &label)) {
        return false;
    }
    map->items = arena_allocate(context->arena, (tables->count + 1) * sizeof *map->items);
    map->count = 0;
    for (size_t i = 0; i < tables->count; i++) {
        const struct json_member *module = &tables->members[i];
        if (json_get_literal(module->value, "impl") == NULL) {
            continue;
        }
        if (!impl_entry_of(context, &label, module, &map->items[map->count])) {
            return false;
        }
        map->count++;
    }
    qsort(map->items, map->count, sizeof *map->items, compare_entries);
    return true;
}

const struct impl_entry *witness_impl_find(const struct impl_map *map, struct text label)
{
    struct impl_entry key = {label, {NULL, 0}};
    return map->count == 0 ? NULL : bsearch(&key, map->items, map->count, sizeof key, compare_entries);
}

bool witness_impl_missing(struct judge_context *context, const struct impl_map *map, const struct text_set *judged)
{
    struct regex label;
    if (!bundle_label_pattern(context->arena, &label)) {
        return false;
    }
    for (size_t i = 0; i < judged->count; i++) {
        if (!regex_fullmatch(&label, judged->items[i])) {
            return judge_error_value(context, "bad judged module label: ", json_string(context->arena, judged->items[i]));
        }
    }
    for (size_t i = 0; i < judged->count; i++) {
        if (witness_impl_find(map, judged->items[i]) == NULL) {
            struct json_value *finding = judge_finding(context, "impl-missing", SEVERITY_ERROR);
            json_put_literal(context->arena, finding, "module", json_string(context->arena, judged->items[i]));
        }
    }
    return true;
}

static bool safe_paths(struct judge_context *context, const struct text_set *paths)
{
    for (size_t i = 0; i < paths->count; i++) {
        const char *reason = repo_path_unsafe_reason(paths->items[i]);
        if (reason != NULL) {
            struct buffer message;
            buffer_start(&message, context->arena);
            buffer_add_string(&message, "bad path in changed paths ");
            pyrepr_text(&message, paths->items[i]);
            buffer_add_string(&message, ": ");
            buffer_add_string(&message, reason);
            return judge_internal_error(context, buffer_text(&message));
        }
    }
    return true;
}

struct scope_work {
    const struct scope_inputs *inputs;
    struct surface surface;
    struct path_parts *parts;
};

static bool impl_changed(const struct scope_work *work, const struct impl_entry *entry)
{
    for (size_t i = 0; entry != NULL && i < entry->globs.count; i++) {
        for (size_t j = 0; j < work->inputs->changed->count; j++) {
            if (glob_matches(&entry->globs.globs[i], work->parts[j])) {
                return true;
            }
        }
    }
    return false;
}

static bool chosen(struct judge_context *context, const struct scope_work *work, size_t position)
{
    struct text module = work->surface.modules.items[position];
    if (text_is(work->inputs->role, "audit")) {
        return mutants_plan_direct_tests(context->arena, &work->surface.index, module).count > 0;
    }
    bool author = text_is(work->inputs->role, "test-author");
    return work->surface.touched[position] || (author && impl_changed(work, witness_impl_find(work->inputs->map, module)));
}

bool witness_scope(struct judge_context *context, const struct scope_inputs *inputs, struct text_set *scope)
{
    struct scope_work work = {inputs, {{NULL, 0}, NULL, {NULL, 0}}, NULL};
    if (!safe_paths(context, inputs->changed) || !witness_surface(context, inputs, &work.surface)) {
        return false;
    }
    work.parts = arena_allocate(context->arena, (inputs->changed->count + 1) * sizeof *work.parts);
    for (size_t i = 0; i < inputs->changed->count; i++) {
        work.parts[i] = glob_split_path(context->arena, inputs->changed->items[i]);
    }
    scope->items = arena_allocate(context->arena, (work.surface.modules.count + 1) * sizeof *scope->items);
    scope->count = 0;
    for (size_t i = 0; i < work.surface.modules.count; i++) {
        if (text_set_has(inputs->judged, work.surface.modules.items[i]) && chosen(context, &work, i)) {
            scope->items[scope->count++] = work.surface.modules.items[i];
        }
    }
    return true;
}
