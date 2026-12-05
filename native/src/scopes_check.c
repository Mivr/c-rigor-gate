#include "scopes.h"

#include "buffer.h"

static bool matches_any(const struct scope *scope, struct path_parts package, struct path_parts build_file)
{
    bool found = false;
    for (size_t index = 0; index < scope->path_count; index++) {
        found = found || glob_matches(&scope->paths[index], package) || glob_matches(&scope->paths[index], build_file);
    }
    return found;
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
                          struct path_parts parts[2])
{
    const struct scope *scope = &file->scopes[module->scope];
    if (!scopes_has_system(scope->kind) || matches_any(&file->scopes[scope->system_index], parts[0], parts[1])) {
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

static bool assign_module(struct judge_context *context, const struct scope_file *file, struct scope_module *module)
{
    struct buffer build_file;
    buffer_start(&build_file, context->arena);
    buffer_add_text(&build_file, module->package);
    buffer_add_string(&build_file, module->package.length > 0 ? "/BUCK" : "BUCK");
    struct path_parts parts[2] = {glob_split_path(context->arena, module->package), glob_split_path(context->arena, buffer_text(&build_file))};
    module->scope = file->count;
    for (size_t index = 0; index < file->count; index++) {
        const struct scope *scope = &file->scopes[index];
        if (scope->kind == SCOPE_SYSTEM || !matches_any(scope, parts[0], parts[1])) {
            continue;
        }
        if (module->scope != file->count) {
            return refuse_pair(context, module->package, file->scopes[module->scope].name, scope->name);
        }
        module->scope = index;
    }
    return module->scope == file->count || inside_system(context, file, module, parts);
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
