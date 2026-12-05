#include "structure_decide.h"

#include "buffer.h"

struct callback_scope {
    struct structure_model *model;
    const struct structure *module;
    struct text_set declared;
    bool *used;
};

static bool fail_entry(struct structure_model *model, const struct structure *module, struct text entry)
{
    struct buffer message;
    buffer_start(&message, model->arena);
    buffer_add_string(&message, "policy: module ");
    buffer_add_text(&message, module->label);
    buffer_add_string(&message, " callbacks names ");
    buffer_add_text(&message, entry);
    bool whole = text_ends_with(entry, text_of(".*"));
    buffer_add_string(&message, whole ? ", which none of its units defines as a record whose function-pointer fields are all const"
                                      : ", which none of its units defines (a struct tag and field, or a function and parameter)");
    return judge_internal_error(model->context, buffer_text(&message));
}

static bool module_defines(const struct structure *module, struct text entry)
{
    for (size_t i = 0; i < module->unit_count; i++) {
        const struct structure_unit *unit = &module->units[i];
        for (size_t j = 0; j < unit->callback_slot_count; j++) {
            if (text_equal(unit->callback_slots[j], entry)) {
                return true;
            }
        }
    }
    return false;
}

static bool open_scope(struct callback_scope *scope, const struct json_value *callbacks)
{
    const struct json_value *listed = callbacks == NULL ? NULL : json_get(callbacks, scope->module->label);
    size_t count = listed == NULL ? 0 : listed->count;
    struct text *entries = arena_allocate(scope->model->arena, (count + 1) * sizeof *entries);
    for (size_t i = 0; i < count; i++) {
        entries[i] = listed->items[i]->string;
        if (!module_defines(scope->module, entries[i])) {
            return fail_entry(scope->model, scope->module, entries[i]);
        }
    }
    text_set_build(scope->model->arena, entries, count, &scope->declared);
    scope->used = arena_allocate(scope->model->arena, (scope->declared.count + 1) * sizeof *scope->used);
    for (size_t i = 0; i < scope->declared.count; i++) {
        scope->used[i] = false;
    }
    return true;
}

static struct text declared_name(struct arena *arena, const struct structure_function *func, const struct structure_site *site)
{
    if (!text_is(site->source_kind, "parameter")) {
        return site->source_name;
    }
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_text(&name, func->name);
    buffer_add_byte(&name, ':');
    buffer_add_text(&name, site->source_name);
    return buffer_text(&name);
}

static struct text whole_record(struct arena *arena, struct text name)
{
    size_t dot = 0;
    while (dot < name.length && name.bytes[dot] != '.') {
        dot++;
    }
    struct buffer whole;
    buffer_start(&whole, arena);
    buffer_add_text(&whole, (struct text){name.bytes, dot});
    buffer_add_string(&whole, ".*");
    return buffer_text(&whole);
}

static bool marks(struct callback_scope *scope, struct text name)
{
    for (size_t i = 0; i < scope->declared.count; i++) {
        if (text_equal(scope->declared.items[i], name)) {
            scope->used[i] = true;
            return true;
        }
    }
    return false;
}

static bool is_declared(struct callback_scope *scope, const struct structure_site *site, struct text name)
{
    if (marks(scope, name)) {
        return true;
    }
    return text_is(site->source_kind, "port") && marks(scope, whole_record(scope->model->arena, name));
}

static void judge_site(struct callback_scope *scope, const struct structure_function *func, const struct structure_site *site)
{
    bool declarable = text_is(site->source_kind, "port") || text_is(site->source_kind, "parameter");
    struct text name = declarable ? declared_name(scope->model->arena, func, site) : text_of("");
    if (text_is(site->source_kind, "const-table") || (declarable && is_declared(scope, site, name))) {
        return;
    }
    struct json_value *finding = structure_finding(scope->model, "fnptr-not-constant", SEVERITY_ERROR);
    structure_put(scope->model, finding, "module", scope->module->label);
    structure_put(scope->model, finding, "function", func->name);
    structure_put(scope->model, finding, "file", site->file);
    structure_put_value(scope->model, finding, "line", site->line);
    structure_put(scope->model, finding, "source", site->source_kind.length > 0 ? site->source_kind : text_of("unknown"));
    if (declarable) {
        structure_put(scope->model, finding, "callback", name);
    }
}

static void stale_findings(const struct callback_scope *scope)
{
    for (size_t i = 0; i < scope->declared.count; i++) {
        if (!scope->used[i]) {
            struct json_value *finding = structure_finding(scope->model, "stale-callback", SEVERITY_ERROR);
            structure_put(scope->model, finding, "module", scope->module->label);
            structure_put(scope->model, finding, "callback", scope->declared.items[i]);
        }
    }
}

static void function_sites(struct callback_scope *scope, const struct structure_function *func)
{
    for (size_t i = 0; i < func->indirect.count; i++) {
        judge_site(scope, func, &func->indirect.items[i]);
    }
}

static bool module_findings(struct structure_model *model, const struct structure *module, const struct json_value *callbacks)
{
    struct callback_scope scope = {model, module, {NULL, 0}, NULL};
    if (!open_scope(&scope, callbacks)) {
        return false;
    }
    for (size_t i = 0; i < module->unit_count; i++) {
        for (size_t j = 0; j < module->units[i].function_count; j++) {
            function_sites(&scope, &module->units[i].functions[j]);
        }
    }
    stale_findings(&scope);
    return true;
}

bool structure_callback_findings(struct structure_model *model, const struct structure_policy *policy)
{
    for (size_t i = 0; i < model->graded_count; i++) {
        if (!structure_is_exempt(model->graded[i]) && !module_findings(model, model->graded[i], policy->callbacks)) {
            return false;
        }
    }
    return true;
}
