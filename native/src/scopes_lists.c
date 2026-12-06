#include "scopes.h"

static const char *const list_names[] = {"data", "host_only", "sim_only"};

const char *scopes_list_name(enum scope_list_kind kind)
{
    return list_names[kind];
}

static bool compile_patterns(struct judge_context *context, const struct json_value *list, struct scope_list *patterns)
{
    patterns->patterns = arena_allocate(context->arena, (list->count + 1) * sizeof *patterns->patterns);
    patterns->count = list->count;
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = glob_compile(context->arena, list->items[index]->string, &patterns->patterns[index], context->failure);
    }
    return good;
}

static bool read_list(struct judge_context *context, const struct json_value *kinds, enum scope_list_kind kind, struct scope_file *file)
{
    const struct json_value *list = json_get_literal(kinds, list_names[kind]);
    struct json_value *empty = json_new(context->arena, JSON_ARRAY);
    if (list != NULL && !json_is_string_list(list)) {
        return scopes_refuse(context, "[kinds] lists patterns of packages: ", text_of(list_names[kind]));
    }
    return compile_patterns(context, list != NULL ? list : empty, &file->lists[kind]);
}

bool scopes_read_lists(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    const struct json_value *kinds = json_get_literal(document, "kinds");
    struct json_value *empty = json_new(context->arena, JSON_OBJECT);
    if (kinds != NULL && kinds->kind != JSON_OBJECT) {
        return scopes_refuse(context, "[kinds] must be a table", text_of(""));
    }
    kinds = kinds != NULL ? kinds : empty;
    bool good = scopes_only_keys(context, kinds, list_names, SCOPE_LIST_COUNT);
    for (size_t index = 0; good && index < SCOPE_LIST_COUNT; index++) {
        good = read_list(context, kinds, (enum scope_list_kind)index, file);
    }
    return good;
}

bool scopes_read_catalog(struct judge_context *context, const struct json_value *table, struct scope *scope)
{
    const struct json_value *catalog = json_get_literal(table, "catalog");
    if (catalog == NULL || catalog->kind != JSON_STRING || catalog->string.length == 0) {
        return scopes_refuse(context, "a generic module names its catalog package: ", scope->name);
    }
    struct scope_place place;
    scopes_place(context->arena, catalog->string, &place);
    if (!scopes_patterns_match(scope->paths, scope->path_count, place.parts)) {
        return scopes_refuse(context, "the catalog of a generic module must lie inside its paths: ", scope->name);
    }
    scope->catalog = catalog->string;
    return true;
}
