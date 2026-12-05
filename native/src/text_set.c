#include "text_set.h"

#include <stdlib.h>
#include <string.h>

static int compare_texts(const void *left, const void *right)
{
    return text_compare(*(const struct text *)left, *(const struct text *)right);
}

void text_sort(struct text *items, size_t count)
{
    if (count > 1) {
        qsort(items, count, sizeof *items, compare_texts);
    }
}

bool text_set_build(struct arena *arena, const struct text *items, size_t count, struct text_set *set)
{
    set->items = arena_allocate(arena, (count + 1) * sizeof *set->items);
    if (count > 0) {
        memcpy(set->items, items, count * sizeof *items);
    }
    text_sort(set->items, count);
    set->count = 0;
    bool unique = true;
    for (size_t i = 0; i < count; i++) {
        if (set->count > 0 && text_equal(set->items[set->count - 1], set->items[i])) {
            unique = false;
            continue;
        }
        set->items[set->count++] = set->items[i];
    }
    return unique;
}

bool text_set_has(const struct text_set *set, struct text value)
{
    return set->count > 0 && bsearch(&value, set->items, set->count, sizeof *set->items, compare_texts) != NULL;
}

size_t text_set_position(const struct text_set *set, struct text value)
{
    const struct text *found = set->count > 0 ? bsearch(&value, set->items, set->count, sizeof *set->items, compare_texts) : NULL;
    return found != NULL ? (size_t)(found - set->items) : set->count;
}

bool text_set_is_subset(const struct text_set *part, const struct text_set *whole)
{
    for (size_t i = 0; i < part->count; i++) {
        if (!text_set_has(whole, part->items[i])) {
            return false;
        }
    }
    return true;
}

static struct text_set filtered(struct arena *arena, const struct text_set *left, const struct text_set *right, bool keep)
{
    struct text_set result = {arena_allocate(arena, (left->count + 1) * sizeof *result.items), 0};
    for (size_t i = 0; i < left->count; i++) {
        if (text_set_has(right, left->items[i]) == keep) {
            result.items[result.count++] = left->items[i];
        }
    }
    return result;
}

struct text_set text_set_minus(struct arena *arena, const struct text_set *left, const struct text_set *right)
{
    return filtered(arena, left, right, false);
}

struct text_set text_set_meet(struct arena *arena, const struct text_set *left, const struct text_set *right)
{
    return filtered(arena, left, right, true);
}

struct text_set text_set_join(struct arena *arena, const struct text_set *left, const struct text_set *right)
{
    struct text *items = arena_allocate(arena, (left->count + right->count + 1) * sizeof *items);
    if (left->count > 0) {
        memcpy(items, left->items, left->count * sizeof *items);
    }
    if (right->count > 0) {
        memcpy(items + left->count, right->items, right->count * sizeof *items);
    }
    struct text_set result;
    text_set_build(arena, items, left->count + right->count, &result);
    return result;
}

struct text_set text_set_of_literals(struct arena *arena, const char *const *literals, size_t count)
{
    struct text *items = arena_allocate(arena, (count + 1) * sizeof *items);
    for (size_t i = 0; i < count; i++) {
        items[i] = text_of(literals[i]);
    }
    struct text_set result;
    text_set_build(arena, items, count, &result);
    return result;
}

struct indexed_text {
    struct text value;
    size_t index;
};

static int compare_indexed(const void *left, const void *right)
{
    const struct indexed_text *first = left;
    const struct indexed_text *second = right;
    int order = text_compare(first->value, second->value);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

size_t text_first_repeat(struct arena *arena, const struct text *items, size_t count)
{
    struct indexed_text *sorted = arena_allocate(arena, (count + 1) * sizeof *sorted);
    for (size_t i = 0; i < count; i++) {
        sorted[i].value = items[i];
        sorted[i].index = i;
    }
    qsort(sorted, count, sizeof *sorted, compare_indexed);
    size_t first = count;
    for (size_t i = 1; i < count; i++) {
        if (text_equal(sorted[i].value, sorted[i - 1].value) && sorted[i].index < first) {
            first = sorted[i].index;
        }
    }
    return first;
}

struct json_value *text_set_json(struct arena *arena, const struct text_set *set)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < set->count; i++) {
        json_append(arena, list, json_string(arena, set->items[i]));
    }
    return list;
}
