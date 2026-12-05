#include "unit_facts.h"

static void add_all(struct arena *arena, struct list *facts, const struct list *others)
{
    const struct fact *items = others->items;
    for (size_t i = 0; i < others->count; i++) {
        struct fact *fact = list_add(arena, facts, sizeof *fact);
        *fact = items[i];
    }
}

static struct text shown_name(const struct collector *collector, unsigned file_index)
{
    struct scanned_file *const *files = collector->files.files.items;
    return files[file_index]->shown;
}

static void add_charged(struct collector *collector, struct list *found)
{
    const struct name_use *uses = collector->uses.items;
    toolchain_code_settle(&collector->toolchain);
    for (size_t i = 0; i < collector->uses.count; i++) {
        const struct id_map *reached = toolchain_code_reach(&collector->toolchain, uses[i].name);
        struct place place = {shown_name(collector, uses[i].file), uses[i].line};
        for (size_t j = 0; reached != NULL && j < reached->pairs.count; j++) {
            fact_add(collector->work.arena, found, names_spelling(collector->names, id_map_key(reached, j)), place);
        }
    }
    add_all(collector->work.arena, found, &collector->toolchain.direct);
}

static struct json_value *identifiers_json(struct collector *collector, struct list *product)
{
    struct arena *arena = collector->work.arena;
    struct fact *gate_facts = collector->gate_identifiers.items;
    for (size_t i = 0; i < collector->gate_identifiers.count; i++) {
        gate_facts[i].gate = true;
    }
    add_all(arena, product, &collector->gate_identifiers);
    facts_sort(product, FACTS_BY_NAME);
    struct json_value *array = facts_json(arena, product, "name");
    const struct fact *items = product->items;
    for (size_t i = 0; i < product->count; i++) {
        json_put_literal(arena, array->items[i], "gate", json_boolean(arena, items[i].gate));
    }
    return array;
}

static void list_library_calls(struct collector *collector, struct list *found)
{
    const struct name_use *sites = collector->call_sites.items;
    for (size_t i = 0; i < collector->call_sites.count; i++) {
        if (id_map_has(&collector->declared, sites[i].name)) {
            struct place place = {shown_name(collector, sites[i].file), sites[i].line};
            fact_add(collector->work.arena, found, names_spelling(collector->names, sites[i].name), place);
        }
    }
}

struct fact_member {
    struct list *facts;
    const char *key;
    const char *name_key;
    bool optional;
};

static void put_facts(struct arena *arena, struct json_value *unit, const struct fact_member *member)
{
    bool by_place = text_is(text_of(member->name_key), "text") || text_is(text_of(member->name_key), "function");
    if (member->facts->count > 0 || !member->optional) {
        facts_sort(member->facts, by_place ? FACTS_BY_PLACE : FACTS_BY_NAME);
        json_put_literal(arena, unit, member->key, facts_json(arena, member->facts, member->name_key));
    }
}

static void put_members(struct collector *collector, struct json_value *unit)
{
    struct list library_calls = {NULL, 0, 0};
    list_library_calls(collector, &library_calls);
    const struct fact_member members[] = {
        {&collector->pragmas, "pragmas", "text", false},
        {&collector->attribute_facts, "attributes", "name", false},
        {&collector->guards.calls, "guards", "function", false},
        {&collector->system_includes, "system_includes", "name", false},
        {&collector->line_directives, "line_directives", "name", false},
        {&collector->stores.found, "stored", "name", true},
        {&collector->escapes.found, "escapes", "name", true},
        {&library_calls, "libc_calls", "name", true},
    };
    for (size_t i = 0; i < sizeof members / sizeof members[0]; i++) {
        put_facts(collector->work.arena, unit, &members[i]);
    }
}

bool unit_facts_add(struct collector *collector, const struct macro_rules *rules, struct json_value *unit)
{
    struct list product = {NULL, 0, 0};
    add_all(collector->work.arena, &product, &collector->identifiers);
    add_charged(collector, &product);
    add_all(collector->work.arena, &product, &collector->guards.misuse);
    if (!macro_facts(collector, rules, &product)) {
        return false;
    }
    json_put_literal(collector->work.arena, unit, "identifiers", identifiers_json(collector, &product));
    put_members(collector, unit);
    return true;
}
