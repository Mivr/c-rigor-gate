#include "semantic_unit.h"

#include "buffer.h"
#include "pyrepr.h"
#include "semantic_table.h"

struct named_site {
    const struct fact_site *site;
    const char *key;
    struct text name;
};

static struct json_value *site_finding(const struct unit_scope *scope, const char *rule, struct named_site named)
{
    const struct fact_site *site = named.site;
    struct arena *arena = scope->context->arena;
    struct json_value *finding = judge_finding(scope->context, rule, SEVERITY_ERROR);
    json_put_literal(arena, finding, "target", json_string(arena, scope->facts->label));
    json_put_literal(arena, finding, "unit", json_string(arena, scope->unit->name));
    json_put_literal(arena, finding, "file", json_string(arena, site->file));
    json_put_literal(arena, finding, "line", site->line);
    json_put_literal(arena, finding, named.key, json_string(arena, named.name));
    return finding;
}

static bool is_gate_identifier(const struct facts_unit *unit, const struct fact_site *site)
{
    for (size_t i = 0; i < unit->gate_identifiers.count; i++) {
        if (fact_site_equal(&unit->gate_identifiers.items[i], site)) {
            return true;
        }
    }
    return false;
}

static bool is_trusted(const struct unit_scope *scope)
{
    return text_set_has(&scope->policy->trusted, scope->facts->label);
}

static void keyword_finding(const struct unit_scope *scope, const struct fact_site *site, const char *extension)
{
    if (semantic_kind_exempt(scope->facts->kind)) {
        return;
    }
    bool gate_owned = is_trusted(scope) || is_gate_identifier(scope->unit, site);
    if (!gate_owned && !semantic_extension_allowed(extension, scope->module)) {
        site_finding(scope, "guarded-feature", (struct named_site){site, "name", site->name});
    }
}

static bool is_gate_trap(const struct unit_scope *scope, const struct fact_site *site)
{
    return text_is(site->name, "__builtin_trap") && text_is(site->file, "rt/require.h") &&
           text_set_has(&scope->facts->deps, text_of("gate//rt:require")) && is_gate_identifier(scope->unit, site);
}

static bool unknown_identifier(const struct unit_scope *scope, struct text name)
{
    struct buffer message;
    buffer_start(&message, scope->context->arena);
    buffer_add_string(&message, "scanner reported unknown identifier ");
    pyrepr_text(&message, name);
    return judge_internal_error(scope->context, buffer_text(&message));
}

static bool identifier_finding(const struct unit_scope *scope, const struct fact_site *site)
{
    const char *extension = semantic_guarded_keyword(site->name);
    if (extension != NULL) {
        keyword_finding(scope, site, extension);
        return true;
    }
    if (is_gate_trap(scope, site) || (semantic_is_shape_fact(site->name) && is_trusted(scope))) {
        return true;
    }
    struct semantic_subject subject = {site->name, scope->module, scope->policy, scope->facts->kind};
    const char *rule = semantic_identifier_rule(subject);
    if (rule == semantic_unknown) {
        return unknown_identifier(scope, site->name);
    }
    if (rule != NULL) {
        site_finding(scope, rule, (struct named_site){site, "name", site->name});
    }
    return true;
}

static void attribute_finding(const struct unit_scope *scope, const struct fact_site *site)
{
    struct text normal = semantic_normalise_attribute(site->name);
    if (semantic_attribute_guarded(normal)) {
        const char *extension = arena_copy(scope->context->arena, normal.bytes, normal.length);
        bool exempt = is_trusted(scope) || semantic_kind_exempt(scope->facts->kind);
        if (!exempt && !semantic_extension_allowed(extension, scope->module)) {
            site_finding(scope, "guarded-feature", (struct named_site){site, "name", normal});
        }
        return;
    }
    if (semantic_attribute_forbidden(normal)) {
        site_finding(scope, "forbidden-attribute", (struct named_site){site, "name", normal});
    }
}

bool semantic_unit_findings(const struct unit_scope *scope)
{
    const struct facts_unit *unit = scope->unit;
    for (size_t i = 0; i < unit->pragmas.count; i++) {
        site_finding(scope, "pragma", (struct named_site){&unit->pragmas.items[i], "text", unit->pragmas.items[i].name});
    }
    for (size_t i = 0; i < unit->line_directives.count; i++) {
        site_finding(scope, "line-directive", (struct named_site){&unit->line_directives.items[i], "name", unit->line_directives.items[i].name});
    }
    for (size_t i = 0; i < unit->identifiers.count; i++) {
        if (!identifier_finding(scope, &unit->identifiers.items[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < unit->attributes.count; i++) {
        attribute_finding(scope, &unit->attributes.items[i]);
    }
    return true;
}
