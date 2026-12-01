#include "ratchet.h"

#include <stdlib.h>

struct placed_leaf {
    struct ratchet_leaf leaf;
    struct text text;
    size_t place;
};

struct expansion {
    struct placed_leaf *items;
    size_t count;
    size_t next_place;
    bool *concrete;
};

static const size_t unplaced = (size_t)-1;

static int compare_numbers(size_t left, size_t right)
{
    return (left > right) - (left < right);
}

static int compare_texts(const void *left, const void *right)
{
    const struct placed_leaf *first = left;
    const struct placed_leaf *second = right;
    int order = text_compare(first->text, second->text);
    return order != 0 ? order : compare_numbers(first->place, second->place);
}

static int compare_paths(const void *left, const void *right)
{
    return ratchet_path_compare(((const struct placed_leaf *)left)->leaf.path, ((const struct placed_leaf *)right)->leaf.path);
}

static struct ratchet_table table_of(struct arena *arena, struct placed_leaf *placed, size_t count)
{
    struct ratchet_table table = {arena_allocate(arena, (count + 1) * sizeof *table.items),
                                  arena_allocate(arena, (count + 1) * sizeof *table.texts), 0};
    for (size_t i = 0; i < count; i++) {
        placed[i].text = ratchet_path_text(arena, placed[i].leaf.path);
    }
    qsort(placed, count, sizeof *placed, compare_texts);
    for (size_t i = 0; i < count; i++) {
        table.count -= i > 0 && text_equal(placed[i - 1].text, placed[i].text) ? 1 : 0;
        table.items[table.count] = placed[i].leaf;
        table.texts[table.count++] = placed[i].text;
    }
    return table;
}

static struct ratchet_table values_table(struct arena *arena, const struct ratchet_leaves *leaves)
{
    struct placed_leaf *placed = arena_allocate(arena, (leaves->count + 1) * sizeof *placed);
    for (size_t i = 0; i < leaves->count; i++) {
        placed[i] = (struct placed_leaf){.leaf = leaves->items[i], .place = i};
    }
    return table_of(arena, placed, leaves->count);
}

static bool has_star(struct ratchet_path path)
{
    for (size_t i = 0; i < path.count; i++) {
        if (text_is(path.parts[i], "*")) {
            return true;
        }
    }
    return false;
}

static bool matches(struct ratchet_path pattern, struct ratchet_path path)
{
    if (pattern.count != path.count) {
        return false;
    }
    for (size_t i = 0; i < path.count; i++) {
        if (!text_is(pattern.parts[i], "*") && !text_equal(pattern.parts[i], path.parts[i])) {
            return false;
        }
    }
    return true;
}

static void add_leaves(struct expansion *expansion, const struct ratchet_leaves *leaves, bool only_literal)
{
    for (size_t i = 0; i < leaves->count; i++) {
        if (!only_literal || !has_star(leaves->items[i].path)) {
            expansion->items[expansion->count++] = (struct placed_leaf){.leaf = leaves->items[i], .place = unplaced};
        }
    }
}

static void keep_unique_paths(struct expansion *expansion)
{
    size_t kept = 0;
    qsort(expansion->items, expansion->count, sizeof *expansion->items, compare_paths);
    for (size_t i = 0; i < expansion->count; i++) {
        if (kept == 0 || compare_paths(&expansion->items[kept - 1], &expansion->items[i]) != 0) {
            expansion->items[kept++] = expansion->items[i];
        }
    }
    expansion->count = kept;
}

static struct placed_leaf *find_path(const struct expansion *expansion, struct ratchet_path path)
{
    struct placed_leaf wanted = {.leaf = {.path = path}};
    return bsearch(&wanted, expansion->items, expansion->count, sizeof wanted, compare_paths);
}

static void mark_concrete(const struct expansion *expansion, const struct ratchet_leaves *leaves)
{
    for (size_t i = 0; i < leaves->count; i++) {
        expansion->concrete[find_path(expansion, leaves->items[i].path) - expansion->items] = true;
    }
}

static void assign(struct expansion *expansion, struct placed_leaf *target, enum ratchet_direction direction)
{
    target->place = target->place == unplaced ? expansion->next_place++ : target->place;
    target->leaf.direction = direction;
}

static void apply_pattern(struct expansion *expansion, const struct ratchet_leaf *pattern)
{
    if (!has_star(pattern->path)) {
        assign(expansion, find_path(expansion, pattern->path), pattern->direction);
        return;
    }
    for (size_t i = 0; i < expansion->count; i++) {
        if (expansion->concrete[i] && matches(pattern->path, expansion->items[i].leaf.path)) {
            assign(expansion, &expansion->items[i], pattern->direction);
        }
    }
}

static struct ratchet_table placed_table(struct arena *arena, const struct expansion *expansion)
{
    size_t kept = 0;
    for (size_t i = 0; i < expansion->count; i++) {
        if (expansion->items[i].place != unplaced) {
            expansion->items[kept++] = expansion->items[i];
        }
    }
    return table_of(arena, expansion->items, kept);
}

static struct ratchet_table spec_table(struct arena *arena, const struct ratchet_leaves *spec, const struct ratchet_leaves *values)
{
    size_t most = spec->count + values[0].count + values[1].count;
    struct expansion expansion = {arena_allocate(arena, (most + 1) * sizeof *expansion.items), 0, 0,
                                  arena_allocate(arena, most + 1)};
    for (size_t i = 0; i <= most; i++) {
        expansion.concrete[i] = false;
    }
    add_leaves(&expansion, spec, true);
    add_leaves(&expansion, &values[0], false);
    add_leaves(&expansion, &values[1], false);
    keep_unique_paths(&expansion);
    mark_concrete(&expansion, &values[0]);
    mark_concrete(&expansion, &values[1]);
    for (size_t i = 0; i < spec->count; i++) {
        apply_pattern(&expansion, &spec->items[i]);
    }
    return placed_table(arena, &expansion);
}

void ratchet_tables_build(struct arena *arena, const struct ratchet_leaves *spec, const struct ratchet_leaves *values, struct ratchet_tables *tables)
{
    tables->spec = spec_table(arena, spec, values);
    tables->before = values_table(arena, &values[0]);
    tables->after = values_table(arena, &values[1]);
}
