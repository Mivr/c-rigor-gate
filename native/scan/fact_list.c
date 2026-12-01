#include "fact_list.h"

#include <stdlib.h>

void fact_add(struct arena *arena, struct list *facts, struct text name, struct place place)
{
    const struct fact *known = facts->items;
    const struct fact *last = facts->count == 0 ? NULL : &known[facts->count - 1];
    if (last != NULL && last->name.bytes == name.bytes && last->name.length == name.length &&
        last->place.file.bytes == place.file.bytes && last->place.line == place.line) {
        return;
    }
    struct fact *fact = list_add(arena, facts, sizeof *fact);
    fact->name = name;
    fact->place = place;
}

static int compare_places(const struct place *left, const struct place *right)
{
    int order = left->file.bytes == right->file.bytes && left->file.length == right->file.length
                    ? 0
                    : text_compare(left->file, right->file);
    return order != 0 ? order : (left->line > right->line) - (left->line < right->line);
}

static int compare_by_name(const void *left, const void *right)
{
    const struct fact *first = left;
    const struct fact *second = right;
    int order = text_compare(first->name, second->name);
    order = order != 0 ? order : compare_places(&first->place, &second->place);
    return order != 0 ? order : (int)first->gate - (int)second->gate;
}

static int compare_by_place(const void *left, const void *right)
{
    const struct fact *first = left;
    const struct fact *second = right;
    int order = compare_places(&first->place, &second->place);
    return order != 0 ? order : text_compare(first->name, second->name);
}

static bool is_repeat(const struct fact *earlier, const struct fact *fact)
{
    return compare_places(&earlier->place, &fact->place) == 0 && text_equal(earlier->name, fact->name);
}

void facts_sort(struct list *facts, enum fact_order order)
{
    struct fact *items = facts->items;
    if (facts->count < 2) {
        return;
    }
    qsort(items, facts->count, sizeof *items, order == FACTS_BY_NAME ? compare_by_name : compare_by_place);
    size_t kept = 1;
    for (size_t i = 1; i < facts->count; i++) {
        if (!is_repeat(&items[kept - 1], &items[i])) {
            items[kept++] = items[i];
        }
    }
    facts->count = kept;
}

struct json_value *facts_json(struct arena *arena, const struct list *facts, const char *name_key)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    const struct fact *items = facts->items;
    for (size_t i = 0; i < facts->count; i++) {
        struct json_value *object = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, object, name_key, json_string(arena, items[i].name));
        json_put_literal(arena, object, "file", json_string(arena, items[i].place.file));
        json_put_literal(arena, object, "line", json_integer(arena, items[i].place.line));
        json_append(arena, array, object);
    }
    return array;
}
