#include "scopes.h"

#include "buffer.h"

#include <stdlib.h>
#include <string.h>

struct labelled_target {
    struct text label;
    const struct json_value *target;
};

struct target_index {
    struct labelled_target *items;
    size_t count;
    bool *reached;
    size_t *queue;
    const struct scope_modules *modules;
    size_t application;
};

static int label_compare(const void *left, const void *right)
{
    return text_compare(((const struct labelled_target *)left)->label, ((const struct labelled_target *)right)->label);
}

static void index_targets(struct arena *arena, const struct json_value *document, struct target_index *index)
{
    const struct json_value *targets = json_get_literal(document, "targets");
    index->items = arena_allocate(arena, (targets->count + 1) * sizeof *index->items);
    index->reached = arena_allocate(arena, (targets->count + 1) * sizeof *index->reached);
    index->queue = arena_allocate(arena, (targets->count + 1) * sizeof *index->queue);
    index->count = 0;
    for (size_t position = 0; position < targets->count; position++) {
        const struct json_value *target = targets->items[position];
        struct labelled_target entry = {json_get_literal(target, "label")->string, target};
        index->items[index->count++] = entry;
    }
    qsort(index->items, index->count, sizeof *index->items, label_compare);
}

static size_t find_target(const struct target_index *index, struct text label)
{
    struct labelled_target key = {label, NULL};
    const struct labelled_target *found = index->count == 0 ? NULL : bsearch(&key, index->items, index->count, sizeof key, label_compare);
    return found == NULL ? index->count : (size_t)(found - index->items);
}

static void reach_from(struct target_index *index, size_t start)
{
    size_t head = 0;
    size_t tail = 0;
    memset(index->reached, 0, (index->count + 1) * sizeof *index->reached);
    index->reached[start] = true;
    index->queue[tail++] = start;
    while (head < tail) {
        const struct json_value *deps = json_get_literal(index->items[index->queue[head++]].target, "deps");
        for (size_t position = 0; deps != NULL && position < deps->count; position++) {
            size_t found = find_target(index, deps->items[position]->string);
            if (found < index->count && !index->reached[found]) {
                index->reached[found] = true;
                index->queue[tail++] = found;
            }
        }
    }
}

static bool module_reached(const struct target_index *index, const struct scope_module *module)
{
    bool reached = false;
    for (size_t position = 0; position < module->target_count; position++) {
        size_t found = find_target(index, module->targets[position].name);
        reached = reached || (found < index->count && index->reached[found]);
    }
    return reached;
}

static bool refuse_unreached(struct judge_context *context, const struct scope_file *file, size_t application, struct text package)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "scopes: the host core package ");
    buffer_add_text(&message, package);
    buffer_add_string(&message, " of the application ");
    buffer_add_text(&message, file->applications[application]);
    buffer_add_string(&message, " is not in the dependency closure of its binary ");
    buffer_add_text(&message, file->binaries[application]);
    return judge_internal_error(context, buffer_text(&message));
}

static bool is_binary(const struct target_index *index, size_t found)
{
    const struct json_value *kind = found < index->count ? json_get_literal(index->items[found].target, "kind") : NULL;
    return kind != NULL && json_is_string(kind, "c_binary");
}

static bool refuse_foreign_core(struct judge_context *context, const struct scope_file *file, size_t application,
                                const struct scope_module *module)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "scopes: the binary ");
    buffer_add_text(&message, file->binaries[application]);
    buffer_add_string(&message, " of the application ");
    buffer_add_text(&message, file->applications[application]);
    buffer_add_string(&message, " reaches the host core package ");
    buffer_add_text(&message, module->package);
    buffer_add_string(&message, " of the application ");
    buffer_add_text(&message, file->applications[file->scopes[module->scope].application_index]);
    return judge_internal_error(context, buffer_text(&message));
}

static bool check_module(struct judge_context *context, const struct scope_file *file, const struct target_index *index,
                         const struct scope_module *module)
{
    size_t application = index->application;
    const struct scope *scope = module->scope < file->count ? &file->scopes[module->scope] : NULL;
    if (scope == NULL || scope->kind != SCOPE_HOST_CORE) {
        return true;
    }
    bool reached = module_reached(index, module);
    if (scope->application_index == application && !reached) {
        return refuse_unreached(context, file, application, module->package);
    }
    if (scope->application_index != application && reached) {
        return refuse_foreign_core(context, file, application, module);
    }
    return true;
}

static bool check_application(struct judge_context *context, const struct scope_file *file, struct target_index *index, size_t application)
{
    size_t found = find_target(index, file->binaries[application]);
    if (!is_binary(index, found)) {
        return scopes_refuse(context, "the binary of an application is no c_binary target: ", file->binaries[application]);
    }
    reach_from(index, found);
    index->application = application;
    bool good = true;
    for (size_t position = 0; good && position < index->modules->count; position++) {
        good = check_module(context, file, index, &index->modules->items[position]);
    }
    return good;
}

bool scopes_check_binaries(struct judge_context *context, const struct scope_file *file, const struct json_value *document,
                           const struct scope_modules *modules)
{
    struct target_index index;
    index_targets(context->arena, document, &index);
    index.modules = modules;
    bool good = true;
    for (size_t application = 0; good && application < file->application_count; application++) {
        good = check_application(context, file, &index, application);
    }
    return good;
}
