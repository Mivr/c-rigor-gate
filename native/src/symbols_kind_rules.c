#include "symbols.h"

#include <string.h>

static struct json_value *kind_finding(const struct symbols_target *target, const char *rule, const char *key, struct text value)
{
    struct json_value *finding = symbols_finding(target->context, rule, target->facts->label);
    json_put_text(target->context->arena, finding, key, value);
    return finding;
}

static void import_findings(const struct symbols_target *target, const struct kind_entry *entry, const struct facts_unit *unit)
{
    struct arena *arena = target->context->arena;
    struct text_set references = symbols_unit_references(arena, unit);
    struct text_set foreign = text_set_minus(arena, &references, &target->own);
    for (size_t index = 0; index < foreign.count; index++) {
        struct text symbol = foreign.items[index];
        if (symbol_owner_find(&target->allowed, symbol) != NULL || symbols_kinds_pure(symbol)) {
            continue;
        }
        struct json_value *finding = kind_finding(target, "module-imports-outside-allowlist", "unit", unit->name);
        json_put_text(arena, finding, "symbol", symbol);
        json_put_text(arena, finding, "scope_kind", text_of(symbols_kind_name(entry->kind)));
    }
}

static void state_findings(const struct symbols_target *target, const struct kind_entry *entry, const struct facts_unit *unit)
{
    bool module = entry->kind == KIND_MODULE || entry->kind == KIND_GENERIC_MODULE;
    const char *rule = module ? "module-has-state" : "library-has-state";
    for (size_t index = 0; index < unit->data_count; index++) {
        if (!text_is(unit->data[index].section, "ro")) {
            struct json_value *finding = kind_finding(target, rule, "unit", unit->name);
            json_put_text(target->context->arena, finding, "symbol", unit->data[index].name);
        }
    }
}

static bool own_system_part(const struct kind_entry *caller, const struct kind_entry *callee)
{
    return callee->part && caller->in_system && caller->owner == callee->owner;
}

static struct text_set used_symbols(const struct symbols_target *target)
{
    struct arena *arena = target->context->arena;
    struct text_set used = {NULL, 0};
    for (size_t index = 0; index < target->facts->unit_count; index++) {
        struct text_set references = symbols_unit_references(arena, &target->facts->units[index]);
        used = text_set_join(arena, &used, &references);
    }
    return text_set_minus(arena, &used, &target->own);
}

static void called_findings(const struct symbols_target *target, const struct kind_entry *entry)
{
    struct text_set used = used_symbols(target);
    for (size_t index = 0; index < used.count; index++) {
        const struct symbol_owner *owner = symbol_owner_find(&target->allowed, used.items[index]);
        const struct kind_entry *callee = owner != NULL ? symbols_kinds_find(target->kinds, owner->dep) : NULL;
        if (callee != NULL && callee->kind == KIND_MODULE && !own_system_part(entry, callee)) {
            struct json_value *finding = kind_finding(target, "module-called-directly", "symbol", used.items[index]);
            json_put_text(target->context->arena, finding, "module", owner->dep);
        }
    }
}

static bool system_may_reach(const struct kind_entry *entry, const struct kind_entry *dep)
{
    return dep->owner == entry->owner;
}

static bool generic_may_reach(const struct kind_entry *entry, const struct kind_entry *dep)
{
    bool own = dep->in_generic && dep->owner == entry->owner;
    bool outside = !dep->in_system && !dep->in_generic;
    bool shared = dep->kind == KIND_LIBRARY || (dep->kind == KIND_DATA && outside);
    return own || shared || (dep->in_generic && dep->catalog) || dep->kind == KIND_NONE;
}

static const char *pure_rule(const struct kind_entry *entry, const struct kind_entry *dep)
{
    if (dep->kind == KIND_DRIVER) {
        return "driver-reached-from-module";
    }
    if (entry->in_generic && !generic_may_reach(entry, dep)) {
        return "generic-module-reaches-outside";
    }
    if (entry->in_system && dep->in_system && !system_may_reach(entry, dep)) {
        return "system-reaches-other-system";
    }
    return dep->host_only && !entry->host_only ? "host-only-reached" : NULL;
}

static const char *dep_rule(const struct kind_entry *entry, const struct kind_entry *dep)
{
    if (dep == NULL) {
        return NULL;
    }
    if (dep->sim_only) {
        return "sim-only-reached";
    }
    return symbols_kind_is_pure(entry->kind) ? pure_rule(entry, dep) : NULL;
}

static void dep_findings(const struct symbols_target *target, const struct kind_entry *entry)
{
    const struct text_set *deps = &target->facts->deps;
    for (size_t index = 0; index < deps->count; index++) {
        const char *rule = dep_rule(entry, symbols_kinds_find(target->kinds, deps->items[index]));
        if (rule != NULL) {
            kind_finding(target, rule, "dep", deps->items[index]);
        }
    }
}

struct reach_walk {
    const struct kind_map *kinds;
    bool *seen;
    size_t *stack;
    size_t depth;
};

static void push_deps(struct reach_walk *walk, const struct text_set *deps)
{
    for (size_t index = 0; index < deps->count; index++) {
        const struct kind_entry *dep = symbols_kinds_find(walk->kinds, deps->items[index]);
        size_t slot = dep == NULL ? 0 : (size_t)(dep - walk->kinds->items);
        if (dep != NULL && !walk->seen[slot]) {
            walk->seen[slot] = true;
            walk->stack[walk->depth++] = slot;
        }
    }
}

static void fixture_findings(const struct symbols_target *target)
{
    struct arena *arena = target->context->arena;
    size_t count = target->kinds->count;
    struct reach_walk walk = {target->kinds, arena_allocate(arena, count + 1), arena_allocate(arena, (count + 1) * sizeof(size_t)), 0};
    memset(walk.seen, 0, count + 1);
    push_deps(&walk, &target->facts->deps);
    while (walk.depth > 0) {
        const struct kind_entry *entry = &target->kinds->items[walk.stack[--walk.depth]];
        if (!entry->fixture) {
            push_deps(&walk, &entry->facts->deps);
        }
    }
    for (size_t index = 0; index < count; index++) {
        if (walk.seen[index] && target->kinds->items[index].fixture) {
            kind_finding(target, "test-only-reached", "dep", target->kinds->items[index].label);
        }
    }
}

void symbols_kind_findings(const struct symbols_target *target)
{
    const struct kind_entry *entry = symbols_kinds_find(target->kinds, target->facts->label);
    if (entry != NULL && !entry->exempt && entry->facts->unit_count > 0) {
        fixture_findings(target);
    }
    if (entry == NULL || entry->kind == KIND_NONE) {
        return;
    }
    for (size_t index = 0; symbols_kind_is_pure(entry->kind) && index < target->facts->unit_count; index++) {
        import_findings(target, entry, &target->facts->units[index]);
        state_findings(target, entry, &target->facts->units[index]);
    }
    if (entry->kind != KIND_HOST_CORE) {
        called_findings(target, entry);
    }
    dep_findings(target, entry);
}
