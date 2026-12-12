#include "symbols.h"

#include "buffer.h"
#include "pycheck.h"
#include "symbols_fuzz.h"
#include "symbols_hooks.h"

#include <stdlib.h>
#include <string.h>

static const char *const test_kinds[] = {"c_test", "c_fuzz"};

struct json_value *symbols_finding(struct judge_context *context, const char *rule, struct text target)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "target", json_string(context->arena, target));
    return finding;
}

static struct json_value *unit_finding(const struct symbols_target *target, const char *rule, const struct facts_unit *unit,
                                       struct text symbol)
{
    struct json_value *finding = symbols_finding(target->context, rule, target->facts->label);
    json_put_text(target->context->arena, finding, "unit", unit->name);
    json_put_text(target->context->arena, finding, "symbol", symbol);
    return finding;
}

static bool is_test_kind(struct text kind)
{
    return text_is(kind, test_kinds[0]) || text_is(kind, test_kinds[1]);
}

static bool has_reserved_prefix(const struct symbols_target *target, struct text symbol)
{
    const struct text_set *prefixes = &target->third->prefixes;
    for (size_t i = 0; i < prefixes->count; i++) {
        struct text prefix = prefixes->items[i];
        if (symbol.length >= prefix.length && memcmp(symbol.bytes, prefix.bytes, prefix.length) == 0) {
            return true;
        }
    }
    return false;
}

struct text_set symbols_unit_references(struct arena *arena, const struct facts_unit *unit)
{
    struct text *names = arena_allocate(arena, (unit->libc_calls.count + 1) * sizeof *names);
    for (size_t i = 0; i < unit->libc_calls.count; i++) {
        names[i] = unit->libc_calls.items[i].name;
    }
    struct text_set called;
    text_set_build(arena, names, unit->libc_calls.count, &called);
    return text_set_join(arena, &unit->undefined, &called);
}

static void reference_finding(const struct symbols_target *target, const struct facts_unit *unit, struct text symbol)
{
    const struct policy_module *module = target->module;
    bool fixed = target->fuzz_linked && symbols_fuzz_denied(symbol);
    bool exempt = text_set_has(&module->deny_exempt, symbol) && !fixed;
    if ((text_set_has(&target->policy->deny, symbol) || fixed) && !exempt) {
        unit_finding(target, "denied-symbol", unit, symbol);
    } else if (symbol_owner_find(&target->allowed, symbol) == NULL && !text_set_has(&module->allow, symbol) && !exempt) {
        unit_finding(target, "undeclared-symbol", unit, symbol);
    }
}

static void unit_findings(const struct symbols_target *target, const struct facts_unit *unit)
{
    struct arena *arena = target->context->arena;
    for (size_t i = 0; i < unit->defined.count; i++) {
        struct text symbol = unit->defined.items[i];
        if (text_set_has(target->reserved, symbol) || has_reserved_prefix(target, symbol)) {
            unit_finding(target, "symbol-collision", unit, symbol);
        }
    }
    for (size_t i = 0; i < unit->weak.count; i++) {
        unit_finding(target, "weak-symbol", unit, unit->weak.items[i]);
    }
    struct text_set references = symbols_unit_references(arena, unit);
    struct text_set foreign = text_set_minus(arena, &references, &target->own);
    for (size_t i = 0; i < foreign.count; i++) {
        reference_finding(target, unit, foreign.items[i]);
    }
}

static struct text_set used_symbols(const struct symbols_target *target)
{
    struct arena *arena = target->context->arena;
    struct text_set used = {NULL, 0};
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        struct text_set references = symbols_unit_references(arena, &target->facts->units[i]);
        used = text_set_join(arena, &used, &references);
    }
    return text_set_minus(arena, &used, &target->own);
}

static void unused_entries(const struct symbols_target *target, const char *list, const struct text_set *entries,
                           const struct text_set *used)
{
    struct judge_context *context = target->context;
    for (size_t i = 0; i < entries->count; i++) {
        struct text symbol = entries->items[i];
        const struct symbol_owner *owner = strcmp(list, "allow") == 0 ? symbol_owner_find(&target->allowed, symbol) : NULL;
        bool unused = !text_set_has(used, symbol);
        if (!unused && owner == NULL) {
            continue;
        }
        struct json_value *finding = judge_finding(context, "unused-allow", SEVERITY_INFO);
        json_put_text(context->arena, finding, "target", target->facts->label);
        json_put_text(context->arena, finding, "list", text_of(list));
        json_put_text(context->arena, finding, "symbol", symbol);
        struct buffer reason;
        buffer_start(&reason, context->arena);
        buffer_add_string(&reason, unused ? "not referenced" : "covered by ");
        buffer_add_text(&reason, unused ? text_of("") : owner->dep);
        json_put_text(context->arena, finding, "reason", buffer_text(&reason));
    }
}

static void unused_allow_findings(const struct symbols_target *target)
{
    struct text_set used = used_symbols(target);
    unused_entries(target, "allow", &target->module->allow, &used);
    unused_entries(target, "deny_exempt", &target->module->deny_exempt, &used);
}

static void defined_findings(const struct symbols_target *target, const struct facts_unit *unit, const struct text_set *exports)
{
    bool fuzz = symbols_fuzz_hooks_judged(target);
    struct text_set unexpected = text_set_minus(target->context->arena, &unit->defined, exports);
    for (size_t j = 0; j < unit->defined.count; j++) {
        if (fuzz && symbols_fuzz_hook(unit->defined.items[j])) {
            unit_finding(target, "fuzz-hook-defined", unit, unit->defined.items[j]);
        }
    }
    for (size_t j = 0; j < unexpected.count; j++) {
        if (!fuzz || !symbols_fuzz_hook(unexpected.items[j])) {
            unit_finding(target, "unexpected-export", unit, unexpected.items[j]);
        }
    }
}

static bool module_judged(const struct symbols_target *target)
{
    return target->policy->module_count > 0 && policy_module_find(target->policy, target->facts->label) != NULL;
}

static void export_findings(const struct symbols_target *target)
{
    const struct policy_module *module = target->module;
    bool fuzz = symbols_fuzz_target(target->facts->kind);
    struct text entry = text_of("LLVMFuzzerTestOneInput");
    struct text_set fuzz_exports = {&entry, 1};
    if (!module->has_exports && !fuzz) {
        if (!is_test_kind(target->facts->kind)) {
            symbols_finding(target->context, "exports-missing", target->facts->label);
        }
        return;
    }
    const struct text_set *exports = module->has_exports ? &module->exports : &fuzz_exports;
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        const struct facts_unit *unit = &target->facts->units[i];
        defined_findings(target, unit, exports);
        for (size_t j = 0; j < unit->mutable_symbols.count; j++) {
            unit_finding(target, "mutable-global-export", unit, unit->mutable_symbols.items[j]);
        }
    }
}

static void system_lib_side(const struct symbols_target *target, const char *rule, const struct text_set *left,
                            const struct text_set *right)
{
    struct text_set missing = text_set_minus(target->context->arena, left, right);
    for (size_t i = 0; i < missing.count; i++) {
        struct json_value *finding = symbols_finding(target->context, rule, target->facts->label);
        json_put_text(target->context->arena, finding, "lib", missing.items[i]);
    }
}

static int compare_data(const void *left, const void *right)
{
    const struct data_object *first = left;
    const struct data_object *second = right;
    int order = text_compare(first->name, second->name);
    order = order != 0 ? order : json_integer_compare(first->size, second->size);
    order = order != 0 ? order : text_compare(first->section, second->section);
    return order != 0 ? order : (int)first->local - (int)second->local;
}

static void mutable_data_unit(const struct symbols_target *target, const struct facts_unit *unit)
{
    struct judge_context *context = target->context;
    struct data_object *sorted = arena_allocate(context->arena, (unit->data_count + 1) * sizeof *sorted);
    if (unit->data_count > 0) {
        memcpy(sorted, unit->data, unit->data_count * sizeof *sorted);
        qsort(sorted, unit->data_count, sizeof *sorted, compare_data);
    }
    for (size_t i = 0; i < unit->data_count; i++) {
        if (text_is(sorted[i].section, "ro")) {
            continue;
        }
        struct json_value *finding = unit_finding(target, "mutable-data", unit, sorted[i].name);
        json_put_literal(context->arena, finding, "size", sorted[i].size);
        json_put_text(context->arena, finding, "section", sorted[i].section);
        json_put_literal(context->arena, finding, "local", json_boolean(context->arena, sorted[i].local));
    }
}

static int compare_sites(const void *left, const void *right)
{
    return fact_site_compare(left, right);
}

static struct fact_site *sorted_sites(struct arena *arena, const struct fact_sites *sites)
{
    struct fact_site *sorted = arena_allocate(arena, (sites->count + 1) * sizeof *sorted);
    if (sites->count > 0) {
        memcpy(sorted, sites->items, sites->count * sizeof *sorted);
        qsort(sorted, sites->count, sizeof *sorted, compare_sites);
    }
    return sorted;
}

static void put_site(struct judge_context *context, struct json_value *finding, const struct fact_site *site)
{
    json_put_text(context->arena, finding, "file", site->file);
    json_put_literal(context->arena, finding, "line", site->line);
}

static void lifetime_unit(const struct symbols_target *target, const struct facts_unit *unit)
{
    struct arena *arena = target->context->arena;
    struct text_set references = symbols_unit_references(arena, unit);
    struct text_set ending = text_set_meet(arena, &references, &target->third->lifetime_exports);
    for (size_t i = 0; i < ending.count; i++) {
        unit_finding(target, "third-party-lifetime-call", unit, ending.items[i]);
    }
    struct fact_site *stored = sorted_sites(arena, &unit->stored);
    for (size_t i = 0; i < unit->stored.count; i++) {
        const char *space = memchr(stored[i].name.bytes, ' ', stored[i].name.length);
        struct text storage = {stored[i].name.bytes, (size_t)(space - stored[i].name.bytes)};
        struct text name = {space + 1, stored[i].name.length - storage.length - 1};
        if (text_set_has(&target->third->lifetime_types, name)) {
            struct json_value *finding = unit_finding(target, "third-party-pointer-stored", unit, name);
            json_put_text(target->context->arena, finding, "storage", storage);
            put_site(target->context, finding, &stored[i]);
        }
    }
}

static void escape_unit(const struct symbols_target *target, const struct facts_unit *unit)
{
    struct judge_context *context = target->context;
    struct fact_site *escapes = sorted_sites(context->arena, &unit->escapes);
    for (size_t i = 0; i < unit->escapes.count; i++) {
        struct text site = escapes[i].name;
        bool call = site.length >= 5 && memcmp(site.bytes, "call ", 5) == 0;
        struct text callee = {site.bytes + (call ? 5 : site.length), call ? site.length - 5 : 0};
        if (call && !text_set_has(&target->third->registration_calls, callee)) {
            continue;
        }
        struct json_value *finding = symbols_finding(context, "stack-address-escape", target->facts->label);
        struct text kind = {site.bytes, call ? 4 : site.length};
        json_put_text(context->arena, finding, "unit", unit->name);
        json_put_text(context->arena, finding, "site", kind);
        json_put_text(context->arena, finding, "callee", callee);
        put_site(context, finding, &escapes[i]);
    }
}

static void per_unit_rules(const struct symbols_target *target)
{
    bool exempt = is_test_kind(target->facts->kind);
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        const struct facts_unit *unit = &target->facts->units[i];
        if (!exempt && !target->module->allow_mutable_data) {
            mutable_data_unit(target, unit);
        }
        if (!exempt && !target->module->owns_ui_objects) {
            lifetime_unit(target, unit);
        }
    }
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        escape_unit(target, &target->facts->units[i]);
    }
}

bool symbols_fuzz_hooks_judged(const struct symbols_target *target)
{
    bool fuzz = symbols_fuzz_target(target->facts->kind);
    return (fuzz || target->fuzz_linked) && module_judged(target) && (target->module->has_exports || fuzz);
}

void symbols_target_findings(const struct symbols_target *target)
{
    for (size_t i = 0; i < target->facts->unit_count; i++) {
        unit_findings(target, &target->facts->units[i]);
    }
    unused_allow_findings(target);
    if (module_judged(target)) {
        export_findings(target);
    }
    system_lib_side(target, "system-lib-not-allowed", &target->facts->system_libs, &target->module->system_libs);
    system_lib_side(target, "system-lib-not-declared", &target->module->system_libs, &target->facts->system_libs);
    per_unit_rules(target);
    symbols_kind_findings(target);
    symbols_hook_findings(target);
}
