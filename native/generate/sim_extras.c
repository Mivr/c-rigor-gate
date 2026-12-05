#include "sim_extras.h"

#include "json_write.h"
#include "pynumber.h"
#include "pyvalue.h"
#include "text_set.h"

#include <stdlib.h>

struct summed_table {
    const char *key;
    const char *fields[2];
};

static bool tables_of(struct pyaccess access, const struct sim_stats *stats, const char *key, struct json_value *tables)
{
    for (size_t i = 0; i < stats->count; i++) {
        struct json_value *table = json_get_literal(stats->shards[i], key);
        if (table != NULL) {
            json_append(access.arena, tables, table);
        }
    }
    return tables->count > 0;
}

static bool refuse_operand(struct pyaccess access, const struct json_value *total, const struct json_value *item)
{
    struct buffer before;
    buffer_start(&before, access.arena);
    buffer_add_string(&before, "unsupported operand type(s) for +=: '");
    buffer_add_string(&before, json_type_name(total));
    buffer_add_string(&before, "' and '");
    return pyaccess_raise_typed(access, buffer_text(&before).bytes, item, "'");
}

static bool refuse_attribute(struct pyaccess access, const struct json_value *value, const char *name)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_byte(&message, '\'');
    buffer_add_string(&message, json_type_name(value));
    buffer_add_string(&message, "' object has no attribute '");
    buffer_add_string(&message, name);
    buffer_add_byte(&message, '\'');
    return pyaccess_raise(access, "AttributeError", buffer_text(&message));
}

static bool add_fields(struct pyaccess access, const struct summed_table *summed, const struct json_value *row, struct json_value *total)
{
    for (size_t i = 0; i < total->count; i++) {
        struct json_value *item = NULL;
        if (!pyaccess_key(access, row, summed->fields[i], &item)) {
            return false;
        }
        if (!pyvalue_is_number(item)) {
            return refuse_operand(access, total->members[i].value, item);
        }
        if (!pynumber_add(access, total->members[i].value, item, &total->members[i].value)) {
            return false;
        }
    }
    return true;
}

static struct json_value *total_of(struct arena *arena, const struct summed_table *summed, struct json_value *merged, struct text name)
{
    struct json_value *total = json_get(merged, name);
    if (total == NULL) {
        total = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, total, summed->fields[0], json_integer(arena, 0));
        json_put_literal(arena, total, summed->fields[1], json_integer(arena, 0));
        json_put(arena, merged, name, total);
    }
    return total;
}

static bool add_table(struct pyaccess access, const struct summed_table *summed, const struct json_value *table, struct json_value *merged)
{
    if (table->kind != JSON_OBJECT) {
        return refuse_attribute(access, table, "items");
    }
    for (size_t i = 0; i < table->count; i++) {
        struct json_value *total = total_of(access.arena, summed, merged, table->members[i].key);
        if (!add_fields(access, summed, table->members[i].value, total)) {
            return false;
        }
    }
    return true;
}

static bool merge_table(struct pyaccess access, const struct sim_stats *stats, const struct summed_table *summed, struct json_value *merged)
{
    struct json_value *tables = json_new(access.arena, JSON_ARRAY);
    if (!tables_of(access, stats, summed->key, tables)) {
        return true;
    }
    struct json_value *joined = json_new(access.arena, JSON_OBJECT);
    for (size_t i = 0; i < tables->count; i++) {
        if (!add_table(access, summed, tables->items[i], joined)) {
            return false;
        }
    }
    json_put_literal(access.arena, merged, summed->key, joined);
    return true;
}

struct unique_items {
    struct json_value *strings;
    struct json_value *others;
    struct json_value *items;
};

static void add_unique_item(struct arena *arena, struct unique_items *unique, struct json_value *item)
{
    bool is_string = item->kind == JSON_STRING;
    struct json_value *seen = is_string ? unique->strings : unique->others;
    struct buffer spelled;
    buffer_start(&spelled, arena);
    if (!is_string) {
        json_write_canonical(&spelled, item, NULL);
    }
    struct text key = is_string ? item->string : buffer_text(&spelled);
    if (json_get(seen, key) == NULL) {
        json_put(arena, seen, key, item);
        json_append(arena, unique->items, item);
    }
}

static bool add_unique(struct pyaccess access, struct unique_items *unique, const struct json_value *iterable)
{
    const struct json_value *items = NULL;
    if (!pyvalue_hashable_items(access, iterable, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        add_unique_item(access.arena, unique, items->items[i]);
    }
    return true;
}

static bool union_of(struct pyaccess access, const struct json_value *tables, struct json_value **items)
{
    struct arena *arena = access.arena;
    struct unique_items unique = {json_new(arena, JSON_OBJECT), json_new(arena, JSON_OBJECT), json_new(arena, JSON_ARRAY)};
    for (size_t i = 0; i < tables->count; i++) {
        if (!add_unique(access, &unique, tables->items[i])) {
            return false;
        }
    }
    *items = unique.items;
    return true;
}

static int compare_strings(const void *left, const void *right)
{
    const struct json_value *const *first = left;
    const struct json_value *const *second = right;
    return text_compare((*first)->string, (*second)->string);
}

static bool sort_union(struct pyaccess access, struct json_value *items)
{
    bool strings = true;
    for (size_t i = 0; i < items->count; i++) {
        strings = strings && items->items[i]->kind == JSON_STRING;
    }
    if (strings) {
        if (items->count > 0) {
            qsort(items->items, items->count, sizeof *items->items, compare_strings);
        }
        return true;
    }
    return pyvalue_sort(access, items->items, items->count);
}

static struct json_value *take_nan(struct json_value *items)
{
    struct json_value *taken = NULL;
    size_t kept = 0;
    for (size_t i = 0; i < items->count; i++) {
        if (!pyvalue_is_number(items->items[i])) {
            return NULL;
        }
    }
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *item = items->items[i];
        taken = pyvalue_is_nan(item) ? item : taken;
        items->items[kept] = item;
        kept += pyvalue_is_nan(item) ? 0 : 1;
    }
    items->count = kept;
    return taken;
}

static void drop_equal_numbers(struct json_value *items)
{
    size_t kept = 0;
    for (size_t i = 0; i < items->count; i++) {
        bool numbers = kept > 0 && pyvalue_is_number(items->items[kept - 1]) && pyvalue_is_number(items->items[i]);
        if (!numbers || pynumber_compare(items->items[kept - 1], items->items[i]) != PYNUMBER_EQUAL) {
            items->items[kept++] = items->items[i];
        }
    }
    items->count = kept;
}

static bool sum_counter(struct pyaccess access, const struct json_value *tables, struct text name, struct json_value **total)
{
    struct pynumber_sum sum;
    pynumber_sum_start(access.arena, &sum);
    for (size_t i = 0; i < tables->count; i++) {
        const struct json_value *table = tables->items[i];
        if (table->kind != JSON_OBJECT) {
            return refuse_attribute(access, table, "get");
        }
        struct json_value *item = json_get(table, name);
        if (item != NULL && !pynumber_sum_add(access, &sum, item)) {
            return false;
        }
    }
    *total = pynumber_sum_finish(access.arena, &sum);
    return true;
}

static bool merge_counters(struct pyaccess access, const struct sim_stats *stats, struct json_value *merged)
{
    struct json_value *tables = json_new(access.arena, JSON_ARRAY);
    if (!tables_of(access, stats, "counters", tables)) {
        return true;
    }
    struct json_value *names = NULL;
    if (!union_of(access, tables, &names) || !sort_union(access, names)) {
        return false;
    }
    struct json_value *joined = json_new(access.arena, JSON_OBJECT);
    for (size_t i = 0; i < names->count; i++) {
        struct json_value *total = NULL;
        if (!sum_counter(access, tables, names->items[i]->string, &total)) {
            return false;
        }
        json_put(access.arena, joined, names->items[i]->string, total);
    }
    json_put_literal(access.arena, merged, "counters", joined);
    return true;
}

static bool merge_screens(struct pyaccess access, const struct sim_stats *stats, struct json_value *merged)
{
    struct json_value *tables = json_new(access.arena, JSON_ARRAY);
    if (!tables_of(access, stats, "screens", tables)) {
        return true;
    }
    struct json_value *names = NULL;
    if (!union_of(access, tables, &names)) {
        return false;
    }
    struct json_value *not_a_number = take_nan(names);
    if (!sort_union(access, names)) {
        return false;
    }
    drop_equal_numbers(names);
    if (not_a_number != NULL) {
        json_append(access.arena, names, not_a_number);
    }
    json_put_literal(access.arena, merged, "screens", names);
    return true;
}

bool sim_extras_merge(struct pyaccess access, const struct sim_stats *stats, struct json_value *merged)
{
    static const struct summed_table tables[] = {{"invariants", {"checked", "violated"}}, {"faults", {"fired", "observed"}}};
    for (size_t i = 0; i < sizeof tables / sizeof tables[0]; i++) {
        if (!merge_table(access, stats, &tables[i], merged)) {
            return false;
        }
    }
    return merge_counters(access, stats, merged) && merge_screens(access, stats, merged);
}

struct keyed_failure {
    struct json_value key;
    struct json_value *failure;
    size_t order;
};

static int compare_failures(const void *left, const void *right)
{
    const struct keyed_failure *first = left;
    const struct keyed_failure *second = right;
    enum pynumber_order order = pynumber_compare(&first->key, &second->key);
    if (order == PYNUMBER_LESS || order == PYNUMBER_GREATER) {
        return order == PYNUMBER_LESS ? -1 : 1;
    }
    return (first->order > second->order) - (first->order < second->order);
}

static bool sort_odd_keys(struct pyaccess access, struct keyed_failure *keyed, struct json_value *failures)
{
    struct json_value **keys = arena_allocate(access.arena, (failures->count + 1) * sizeof *keys);
    for (size_t i = 0; i < failures->count; i++) {
        keys[i] = &keyed[i].key;
    }
    if (!pyvalue_sort(access, keys, failures->count)) {
        return false;
    }
    for (size_t i = 0; i < failures->count; i++) {
        failures->items[i] = ((const struct keyed_failure *)(const void *)keys[i])->failure;
    }
    return true;
}

bool sim_sort_failures(struct pyaccess access, struct json_value *failures)
{
    struct keyed_failure *keyed = arena_allocate(access.arena, (failures->count + 1) * sizeof *keyed);
    bool numbers = true;
    for (size_t i = 0; i < failures->count; i++) {
        struct json_value *key = NULL;
        if (!pyaccess_key(access, failures->items[i], "index", &key)) {
            return false;
        }
        keyed[i] = (struct keyed_failure){*key, failures->items[i], i};
        numbers = numbers && pyvalue_is_number(key) && !pyvalue_is_nan(key);
    }
    if (!numbers || failures->count == 0) {
        return sort_odd_keys(access, keyed, failures);
    }
    qsort(keyed, failures->count, sizeof *keyed, compare_failures);
    for (size_t i = 0; i < failures->count; i++) {
        failures->items[i] = keyed[i].failure;
    }
    return true;
}
