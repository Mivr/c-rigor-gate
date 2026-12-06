#include "scopes.h"

#include "buffer.h"

bool scopes_patterns_match(const struct glob *patterns, size_t count, const struct path_parts parts[2])
{
    bool found = false;
    for (size_t index = 0; index < count; index++) {
        found = found || glob_matches(&patterns[index], parts[0]) || glob_matches(&patterns[index], parts[1]);
    }
    return found;
}

void scopes_place(struct arena *arena, struct text package, struct scope_place *place)
{
    struct buffer build_file;
    buffer_start(&build_file, arena);
    buffer_add_text(&build_file, package);
    buffer_add_string(&build_file, package.length > 0 ? "/BUCK" : "BUCK");
    place->package = package;
    place->parts[0] = glob_split_path(arena, package);
    place->parts[1] = glob_split_path(arena, buffer_text(&build_file));
}

static bool refuse_pair(struct judge_context *context, struct text package, struct text first, struct text second)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "scopes: the package ");
    buffer_add_text(&message, package);
    buffer_add_string(&message, " is in two scopes, ");
    buffer_add_text(&message, first);
    buffer_add_string(&message, " and ");
    buffer_add_text(&message, second);
    return judge_internal_error(context, buffer_text(&message));
}

static bool inside_system(struct judge_context *context, const struct scope_file *file, const struct scope_module *module,
                          const struct path_parts parts[2])
{
    const struct scope *scope = &file->scopes[module->scope];
    const struct scope *system = &file->scopes[scope->system_index];
    if (!scopes_has_system(scope->kind) || scopes_patterns_match(system->paths, system->path_count, parts)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "scopes: the package ");
    buffer_add_text(&message, module->package);
    buffer_add_string(&message, " of the ");
    buffer_add_string(&message, scopes_kind_name(scope->kind));
    buffer_add_string(&message, " ");
    buffer_add_text(&message, scope->name);
    buffer_add_string(&message, " lies outside the paths of its system ");
    buffer_add_text(&message, scope->system);
    return judge_internal_error(context, buffer_text(&message));
}

bool scopes_match(struct judge_context *context, const struct scope_file *file, const struct scope_place *place, size_t *found)
{
    *found = file->count;
    for (size_t index = 0; index < file->count; index++) {
        const struct scope *scope = &file->scopes[index];
        if (scope->kind == SCOPE_SYSTEM || !scopes_patterns_match(scope->paths, scope->path_count, place->parts)) {
            continue;
        }
        if (*found != file->count) {
            return refuse_pair(context, place->package, file->scopes[*found].name, scope->name);
        }
        *found = index;
    }
    return true;
}

static bool assign_module(struct judge_context *context, const struct scope_file *file, struct scope_module *module)
{
    struct scope_place place;
    scopes_place(context->arena, module->package, &place);
    return scopes_match(context, file, &place, &module->scope) &&
           (module->scope == file->count || inside_system(context, file, module, place.parts));
}

bool scopes_assign(struct judge_context *context, const struct scope_file *file, struct scope_modules *modules)
{
    bool good = true;
    for (size_t index = 0; good && index < modules->count; index++) {
        good = assign_module(context, file, &modules->items[index]);
    }
    return good;
}

bool scopes_check(struct judge_context *context, const struct json_value *scope_document, const struct json_value *modules_document)
{
    if (scope_document == NULL) {
        judge_finding(context, "no-scopes", SEVERITY_INFO);
        return true;
    }
    struct scope_file *file = arena_allocate(context->arena, sizeof *file);
    struct scope_modules *modules = arena_allocate(context->arena, sizeof *modules);
    if (!scopes_read_file(context, scope_document, file) || !scopes_read_modules(context, modules_document, modules) ||
        !scopes_assign(context, file, modules) || !scopes_check_binaries(context, file, modules_document, modules)) {
        return false;
    }
    scopes_findings(context, file, modules);
    return true;
}
