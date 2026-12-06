#include "symbols_kinds.h"

#include "scopes.h"

#include <stdlib.h>
#include <string.h>

static const char *const pure_set[] = {
    "memcpy", "memmove", "memset", "memcmp", "bcmp",
    "memchr",
    "strlen", "strnlen", "strcmp", "strncmp", "strchr", "strrchr", "strstr", "strspn", "strcspn", "strpbrk",
};
static const char *const kind_names[] = {"none", "module", "generic_module", "library", "data", "driver", "host_core"};
static const enum target_kind scope_kinds[] = {KIND_LIBRARY, KIND_DRIVER, KIND_HOST_CORE, KIND_MODULE, KIND_MODULE, KIND_GENERIC_MODULE, KIND_NONE};
static const char *const exempt_kinds[] = {"c_test", "c_fuzz", "c_sim"};

bool symbols_kinds_pure(struct text symbol)
{
    bool pure = false;
    for (size_t index = 0; index < sizeof pure_set / sizeof pure_set[0]; index++) {
        pure = pure || text_is(symbol, pure_set[index]);
    }
    return pure;
}

const char *symbols_kind_name(enum target_kind kind)
{
    return kind_names[kind];
}

bool symbols_kind_is_pure(enum target_kind kind)
{
    return kind == KIND_MODULE || kind == KIND_GENERIC_MODULE || kind == KIND_LIBRARY || kind == KIND_DATA;
}

static bool exempt_kind(struct text kind)
{
    bool exempt = false;
    for (size_t index = 0; index < sizeof exempt_kinds / sizeof exempt_kinds[0]; index++) {
        exempt = exempt || text_is(kind, exempt_kinds[index]);
    }
    return exempt;
}

static struct text package_of(struct text label)
{
    size_t start = text_starts_with(label, text_of("//")) ? 2 : 0;
    size_t end = start;
    while (end < label.length && label.bytes[end] != ':') {
        end++;
    }
    struct text package = {label.bytes + start, end - start};
    return package;
}

static int entry_compare(const void *left, const void *right)
{
    const struct kind_entry *first = left;
    const struct kind_entry *second = right;
    return text_compare(first->label, second->label);
}

const struct kind_entry *symbols_kinds_find(const struct kind_map *map, struct text label)
{
    struct kind_entry key = {label, NULL, KIND_NONE, false, false, false, false, false, false, false, false, 0};
    return map->count == 0 ? NULL : bsearch(&key, map->items, map->count, sizeof key, entry_compare);
}

static void note_scope(const struct scope_file *file, size_t found, struct text package, struct kind_entry *entry)
{
    const struct scope *scope = found == file->count ? NULL : &file->scopes[found];
    entry->kind = scope == NULL ? KIND_NONE : scope_kinds[scope->kind];
    entry->in_system = scope != NULL && scopes_has_system(scope->kind);
    entry->in_generic = scope != NULL && scope->kind == SCOPE_GENERIC_MODULE;
    entry->catalog = entry->in_generic && text_equal(package, scope->catalog);
    entry->part = scope != NULL && scope->kind == SCOPE_SYSTEM_PART;
    entry->owner = entry->in_system ? scope->system_index : found;
}

static void clear_kind(struct kind_entry *entry)
{
    entry->kind = KIND_NONE;
    entry->host_only = false;
    entry->in_system = false;
    entry->in_generic = false;
    entry->catalog = false;
    entry->part = false;
}

static bool lists_agree(struct judge_context *context, const struct kind_entry *entry, bool data)
{
    int lists = (data ? 1 : 0) + (entry->host_only ? 1 : 0) + (entry->sim_only ? 1 : 0);
    return lists < 2 || scopes_refuse(context, "[kinds] names a package in two of its lists: ", entry->label);
}

static bool override_kind(struct judge_context *context, struct kind_entry *entry, bool data, bool sim)
{
    entry->sim_only = sim;
    if (!lists_agree(context, entry, data)) {
        return false;
    }
    if (entry->kind == KIND_NONE || sim) {
        clear_kind(entry);
        return true;
    }
    if (data && (entry->kind == KIND_DRIVER || entry->kind == KIND_HOST_CORE)) {
        return scopes_refuse(context, "[kinds] data names a package of a driver or of the host core: ", entry->label);
    }
    if (entry->host_only && entry->kind != KIND_LIBRARY) {
        return scopes_refuse(context, "[kinds] host_only names a package that is not a library: ", entry->label);
    }
    entry->kind = data ? KIND_DATA : entry->kind;
    return true;
}

static bool place_target(struct judge_context *context, const struct scope_file *file, const struct facts *item, struct kind_entry *entry)
{
    struct scope_place place;
    size_t found = file->count;
    scopes_place(context->arena, package_of(item->label), &place);
    if (!scopes_match(context, file, &place, &found)) {
        return false;
    }
    const struct scope_list *data = &file->lists[SCOPE_LIST_DATA];
    const struct scope_list *host_only = &file->lists[SCOPE_LIST_HOST_ONLY];
    const struct scope_list *sim = &file->lists[SCOPE_LIST_SIM_ONLY];
    entry->label = item->label;
    entry->facts = item;
    note_scope(file, found, place.package, entry);
    entry->host_only = scopes_patterns_match(host_only->patterns, host_only->count, place.parts);
    return override_kind(context, entry, scopes_patterns_match(data->patterns, data->count, place.parts),
                         scopes_patterns_match(sim->patterns, sim->count, place.parts));
}

static bool pattern_used(struct arena *arena, const struct glob *pattern, const struct facts_list *products)
{
    bool used = false;
    for (size_t index = 0; !used && index < products->count; index++) {
        struct scope_place place;
        scopes_place(arena, package_of(products->items[index]->label), &place);
        used = scopes_patterns_match(pattern, 1, place.parts);
    }
    return used;
}

static bool patterns_used(struct judge_context *context, const struct scope_file *file, const struct facts_list *products)
{
    for (size_t kind = 0; kind < SCOPE_LIST_COUNT; kind++) {
        const struct scope_list *list = &file->lists[kind];
        for (size_t index = 0; index < list->count; index++) {
            if (!pattern_used(context->arena, &list->patterns[index], products)) {
                return scopes_refuse(context, "a pattern of [kinds] matches no package: ", list->patterns[index].pattern);
            }
        }
    }
    return true;
}

static bool test_unit(struct text name)
{
    bool inside = text_starts_with(name, text_of("tests/"));
    for (size_t index = 0; !inside && index < name.length; index++) {
        struct text rest = {name.bytes + index, name.length - index};
        inside = name.bytes[index] == '/' && text_starts_with(rest, text_of("/tests/"));
    }
    return inside;
}

static bool fixture_library(const struct facts *item)
{
    bool fixture = text_is(item->kind, "c_library") && item->unit_count > 0;
    for (size_t index = 0; fixture && index < item->unit_count; index++) {
        fixture = test_unit(item->units[index].name);
    }
    return fixture;
}

static void exempt_targets(struct kind_map *map)
{
    for (size_t index = 0; index < map->count; index++) {
        struct kind_entry *entry = &map->items[index];
        entry->fixture = fixture_library(entry->facts);
        entry->exempt = entry->fixture || exempt_kind(entry->facts->kind);
        if (entry->exempt) {
            clear_kind(entry);
        }
    }
}

static bool place_unscoped(const struct facts_list *products, struct kind_map *map)
{
    for (size_t index = 0; index < products->count; index++) {
        struct kind_entry *entry = &map->items[map->count++];
        memset(entry, 0, sizeof *entry);
        entry->label = products->items[index]->label;
        entry->facts = products->items[index];
    }
    if (map->count > 0) {
        qsort(map->items, map->count, sizeof *map->items, entry_compare);
        exempt_targets(map);
    }
    return true;
}

bool symbols_kinds_build(struct judge_context *context, const struct json_value *scopes, const struct facts_list *products,
                         struct kind_map *map)
{
    struct scope_file *file = arena_allocate(context->arena, sizeof *file);
    map->items = arena_allocate(context->arena, (products->count + 1) * sizeof *map->items);
    map->count = 0;
    if (scopes == NULL) {
        return place_unscoped(products, map);
    }
    bool good = scopes_read_file(context, scopes, file) && patterns_used(context, file, products);
    for (size_t index = 0; good && index < products->count; index++) {
        good = place_target(context, file, products->items[index], &map->items[map->count++]);
    }
    if (good && map->count > 0) {
        qsort(map->items, map->count, sizeof *map->items, entry_compare);
        exempt_targets(map);
    }
    return good;
}
