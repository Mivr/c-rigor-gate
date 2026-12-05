#include "scopes.h"

#include "buffer.h"

#include <string.h>

struct cap_check {
    const char *rule;
    const char *key;
    long long count;
    long long cap;
};

struct scope_tally {
    long long *modules;
    long long *lines;
    long long *subsystems;
    long long unscoped;
};

static void put_number(struct judge_context *context, struct json_value *finding, const char *key, long long number)
{
    json_put_literal(context->arena, finding, key, json_integer(context->arena, number));
}

static struct json_value *scope_finding(struct judge_context *context, const char *rule, const struct scope *scope)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_text(context->arena, finding, "scope", scope->name);
    json_put_literal(context->arena, finding, "scope_kind", json_literal(context->arena, scopes_kind_name(scope->kind)));
    return finding;
}

static void unscoped_findings(struct judge_context *context, const struct scope_module *module)
{
    for (size_t index = 0; index < module->target_count; index++) {
        struct json_value *finding = judge_target_finding(context, "target-without-scope", module->targets[index].name);
        json_put_text(context->arena, finding, "package", module->package);
    }
}

static void module_finding(struct judge_context *context, const struct scope_file *file, const struct scope_module *module)
{
    const struct scope *scope = &file->scopes[module->scope];
    long long cap = file->caps[scope->kind == SCOPE_DRIVER ? SCOPE_CAP_DRIVER_LINES : SCOPE_CAP_MODULE_LINES];
    if (scope->kind == SCOPE_HOST_CORE || module->code_lines <= cap) {
        return;
    }
    struct json_value *finding = scope_finding(context, "module-too-large", scope);
    json_put_text(context->arena, finding, "target", buffer_wrapped(context->arena, "//", module->package, ""));
    put_number(context, finding, "code_lines", module->code_lines);
    put_number(context, finding, "cap", cap);
}

static void count_modules(struct judge_context *context, const struct scope_file *file, const struct scope_modules *modules,
                          struct scope_tally *tally)
{
    for (size_t index = 0; index < modules->count; index++) {
        const struct scope_module *module = &modules->items[index];
        if (module->scope == file->count) {
            unscoped_findings(context, module);
            tally->unscoped++;
            continue;
        }
        tally->modules[module->scope]++;
        tally->lines[module->scope] += module->code_lines;
        module_finding(context, file, module);
    }
}

static void over_cap(struct judge_context *context, struct text name, const char *kind, struct cap_check check)
{
    if (check.count <= check.cap) {
        return;
    }
    struct json_value *finding = judge_finding(context, check.rule, SEVERITY_ERROR);
    json_put_text(context->arena, finding, "scope", name);
    json_put_literal(context->arena, finding, "scope_kind", json_literal(context->arena, kind));
    put_number(context, finding, check.key, check.count);
    put_number(context, finding, "cap", check.cap);
}

static void core_findings(struct judge_context *context, const struct scope_file *file, const struct scope_tally *tally)
{
    for (size_t application = 0; application < file->application_count; application++) {
        struct cap_check core = {"module-too-large", "code_lines", 0, file->caps[SCOPE_CAP_HOST_CORE_LINES]};
        for (size_t index = 0; index < file->count; index++) {
            const struct scope *scope = &file->scopes[index];
            bool owned = scope->kind == SCOPE_HOST_CORE && scope->application_index == application;
            core.count += owned ? tally->lines[index] : 0;
        }
        over_cap(context, file->applications[application], "application", core);
    }
}

static void scope_findings(struct judge_context *context, const struct scope_file *file, const struct scope_tally *tally)
{
    for (size_t index = 0; index < file->count; index++) {
        const struct scope *scope = &file->scopes[index];
        struct cap_check system = {"system-too-many-subsystems", "subsystems", tally->subsystems[index],
                                   file->caps[SCOPE_CAP_SYSTEM_SUBSYSTEMS]};
        struct cap_check subsystem = {"subsystem-too-many-modules", "modules", tally->modules[index],
                                      file->caps[SCOPE_CAP_SUBSYSTEM_MODULES]};
        struct cap_check part = {"system-part-too-many-modules", "modules", tally->modules[index],
                                 file->caps[SCOPE_CAP_SYSTEM_PART_MODULES]};
        if (scope->kind == SCOPE_SYSTEM) {
            over_cap(context, scope->name, scopes_kind_name(scope->kind), system);
        } else if (scope->kind == SCOPE_SUBSYSTEM) {
            over_cap(context, scope->name, scopes_kind_name(scope->kind), subsystem);
        } else if (scope->kind == SCOPE_SYSTEM_PART) {
            over_cap(context, scope->name, scopes_kind_name(scope->kind), part);
        }
    }
    core_findings(context, file, tally);
}

static void put_metadata(struct judge_context *context, const struct scope_file *file, const struct scope_modules *modules,
                         const struct scope_tally *tally)
{
    struct json_value *metadata = context->result->metadata;
    struct json_value *names = json_new(context->arena, JSON_ARRAY);
    for (size_t index = 0; index < file->application_count; index++) {
        json_append(context->arena, names, json_string(context->arena, file->applications[index]));
    }
    json_put_literal(context->arena, metadata, "applications", names);
    put_number(context, metadata, "modules", (long long)modules->count);
    put_number(context, metadata, "unscoped", tally->unscoped);
    put_number(context, metadata, "scopes", (long long)file->count);
}

void scopes_findings(struct judge_context *context, const struct scope_file *file, const struct scope_modules *modules)
{
    size_t size = (file->count + 1) * sizeof(long long);
    struct scope_tally tally = {arena_allocate(context->arena, size), arena_allocate(context->arena, size),
                                arena_allocate(context->arena, size), 0};
    memset(tally.modules, 0, size);
    memset(tally.lines, 0, size);
    memset(tally.subsystems, 0, size);
    for (size_t index = 0; index < file->count; index++) {
        const struct scope *scope = &file->scopes[index];
        tally.subsystems[scope->system_index] += scope->kind == SCOPE_SUBSYSTEM ? 1 : 0;
    }
    count_modules(context, file, modules, &tally);
    scope_findings(context, file, &tally);
    put_metadata(context, file, modules, &tally);
}
