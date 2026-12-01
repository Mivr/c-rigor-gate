#include "pyset.h"

#include "pycheck.h"
#include "pyvalue.h"

#include <stdlib.h>

enum value_class { CLASS_STRING, CLASS_NUMBER, CLASS_NULL };

struct placed_value {
    struct json_value *value;
    size_t position;
};

static enum value_class class_of(const struct json_value *value)
{
    if (value->kind == JSON_STRING) {
        return CLASS_STRING;
    }
    return value->kind == JSON_NULL ? CLASS_NULL : CLASS_NUMBER;
}

static int compare_values(const struct json_value *first, const struct json_value *second)
{
    int order = (int)class_of(first) - (int)class_of(second);
    if (order != 0 || class_of(first) == CLASS_NULL) {
        return order;
    }
    return class_of(first) == CLASS_STRING ? text_compare(first->string, second->string) : pycheck_number_compare(first, second);
}

static int compare_positions(const void *left, const void *right)
{
    size_t first = ((const struct placed_value *)left)->position;
    size_t second = ((const struct placed_value *)right)->position;
    return (first > second) - (first < second);
}

static int compare_placed(const void *left, const void *right)
{
    int order = compare_values(((const struct placed_value *)left)->value, ((const struct placed_value *)right)->value);
    return order != 0 ? order : compare_positions(left, right);
}

static size_t sorted_unique(struct arena *arena, struct json_value *const *items, size_t count, struct placed_value **unique)
{
    struct placed_value *placed = arena_allocate(arena, (count + 1) * sizeof *placed);
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        placed[i].value = items[i];
        placed[i].position = i;
    }
    qsort(placed, count, sizeof *placed, compare_placed);
    for (size_t i = 0; i < count; i++) {
        if (kept == 0 || compare_values(placed[kept - 1].value, placed[i].value) != 0) {
            placed[kept++] = placed[i];
        }
    }
    *unique = placed;
    return kept;
}

static struct pyset values_of(struct arena *arena, const struct placed_value *placed, size_t count)
{
    struct pyset set = {arena_allocate(arena, (count + 1) * sizeof *set.items), count};
    for (size_t i = 0; i < count; i++) {
        set.items[i] = placed[i].value;
    }
    return set;
}

void pyset_build(struct arena *arena, struct json_value *const *items, size_t count, struct pyset *set)
{
    struct placed_value *unique = NULL;
    size_t kept = sorted_unique(arena, items, count, &unique);
    *set = values_of(arena, unique, kept);
}

static int compare_members(const void *left, const void *right)
{
    return compare_values(*(struct json_value *const *)left, *(struct json_value *const *)right);
}

bool pyset_has(const struct pyset *set, const struct json_value *value)
{
    struct json_value *wanted = (struct json_value *)(size_t)value;
    return bsearch(&wanted, set->items, set->count, sizeof wanted, compare_members) != NULL;
}

struct pyset pyset_distinct(struct arena *arena, struct json_value *const *items, size_t count)
{
    struct placed_value *unique = NULL;
    size_t kept = sorted_unique(arena, items, count, &unique);
    qsort(unique, kept, sizeof *unique, compare_positions);
    return values_of(arena, unique, kept);
}

bool pyset_sorted(struct pyaccess access, struct json_value *const *items, size_t count, struct json_value **list)
{
    struct pyset distinct = pyset_distinct(access.arena, items, count);
    if (!pyvalue_sort(access, distinct.items, distinct.count)) {
        return false;
    }
    *list = json_new(access.arena, JSON_ARRAY);
    for (size_t i = 0; i < distinct.count; i++) {
        json_append(access.arena, *list, distinct.items[i]);
    }
    return true;
}
