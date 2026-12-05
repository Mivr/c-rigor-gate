#include "ratchet_keys.h"

#include "buffer.h"
#include "pyrepr.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

enum { DEEPEST_LEVEL = 995, MESSAGE_LEVELS = 2 };

struct leaf_walk {
    struct pyaccess access;
    struct ratchet_leaves *found;
    struct text *parts;
};

struct walked {
    const struct json_value *value;
    size_t depth;
};

static bool is_plain(struct text part)
{
    for (size_t i = 0; i < part.length; i++) {
        char byte = part.bytes[i];
        bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
        if (!letter && !(byte >= '0' && byte <= '9') && byte != '_' && byte != '-') {
            return false;
        }
    }
    return part.length > 0;
}

struct text ratchet_path_text(struct arena *arena, struct ratchet_path path)
{
    struct buffer out;
    if (path.count == 1) {
        return path.parts[0];
    }
    buffer_start(&out, arena);
    for (size_t i = 0; i < path.count; i++) {
        const char *quote = is_plain(path.parts[i]) ? "" : "\"";
        buffer_add_string(&out, i == 0 ? "" : ".");
        buffer_add_string(&out, quote);
        buffer_add_text(&out, path.parts[i]);
        buffer_add_string(&out, quote);
    }
    return buffer_text(&out);
}

int ratchet_path_compare(struct ratchet_path left, struct ratchet_path right)
{
    for (size_t i = 0; i < left.count && i < right.count; i++) {
        int order = text_compare(left.parts[i], right.parts[i]);
        if (order != 0) {
            return order;
        }
    }
    return (left.count > right.count) - (left.count < right.count);
}

static void add_leaf(struct leaf_walk *walk, struct walked place, enum ratchet_direction direction)
{
    struct arena *arena = walk->access.arena;
    struct ratchet_leaves *found = walk->found;
    if (found->count == found->capacity) {
        size_t capacity = found->capacity * 2 + 16;
        struct ratchet_leaf *grown = arena_allocate(arena, capacity * sizeof *grown);
        if (found->count > 0) {
            memcpy(grown, found->items, found->count * sizeof *grown);
        }
        found->items = grown;
        found->capacity = capacity;
    }
    struct text *parts = arena_allocate(arena, place.depth * sizeof *parts);
    memcpy(parts, walk->parts, place.depth * sizeof *parts);
    found->items[found->count++] = (struct ratchet_leaf){{parts, place.depth}, place.value, direction};
}

static bool too_deep(const struct leaf_walk *walk, size_t depth)
{
    return depth > DEEPEST_LEVEL && !pyaccess_raise(walk->access, "RecursionError", text_of("maximum recursion depth exceeded"));
}

static bool refuse_entry(const struct leaf_walk *walk, struct walked place, const char *after)
{
    struct buffer message;
    if (place.depth > 1 && too_deep(walk, place.depth + MESSAGE_LEVELS)) {
        return false;
    }
    buffer_start(&message, walk->access.arena);
    buffer_add_string(&message, "spec entry ");
    pyrepr_text(&message, ratchet_path_text(walk->access.arena, (struct ratchet_path){walk->parts, place.depth}));
    buffer_add_string(&message, after);
    return pyaccess_raise(walk->access, "InternalError", buffer_text(&message));
}

static bool holds_tables(const struct json_value *entry)
{
    for (size_t i = 0; i < entry->count; i++) {
        if (entry->members[i].value->kind != JSON_OBJECT) {
            return false;
        }
    }
    return entry->count > 0 && json_get_literal(entry, "direction") == NULL;
}

static bool take_direction(struct leaf_walk *walk, struct walked place)
{
    const struct json_value *direction = json_get_literal(place.value, "direction");
    static const char *const names[] = {"down", "up", "shrink"};
    if (direction == NULL || place.value->count != 1) {
        return refuse_entry(walk, place, " must be a table with only 'direction'");
    }
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (json_is_string(direction, names[i])) {
            add_leaf(walk, place, (enum ratchet_direction)i);
            return true;
        }
    }
    return refuse_entry(walk, place, " has an unknown direction");
}

static bool walk_spec(struct leaf_walk *walk, struct walked place)
{
    if (place.value->kind != JSON_OBJECT) {
        return refuse_entry(walk, place, " must be a table with only 'direction'");
    }
    if (!holds_tables(place.value)) {
        return take_direction(walk, place);
    }
    for (size_t i = 0; i < place.value->count; i++) {
        walk->parts[place.depth] = place.value->members[i].key;
        if (too_deep(walk, place.depth + 1) || !walk_spec(walk, (struct walked){place.value->members[i].value, place.depth + 1})) {
            return false;
        }
    }
    return true;
}

bool ratchet_keys_spec(struct pyaccess access, const struct json_value *table, struct ratchet_leaves *spec)
{
    struct leaf_walk walk = {access, spec, arena_allocate(access.arena, (DEEPEST_LEVEL + 2) * sizeof(struct text))};
    *spec = (struct ratchet_leaves){NULL, 0, 0};
    for (size_t i = 0; i < table->count; i++) {
        walk.parts[0] = table->members[i].key;
        if (!walk_spec(&walk, (struct walked){table->members[i].value, 1})) {
            return false;
        }
    }
    return true;
}

static bool walk_flat(struct leaf_walk *walk, struct walked place)
{
    if (place.value->kind != JSON_OBJECT) {
        add_leaf(walk, place, RATCHET_DOWN);
        return true;
    }
    for (size_t i = 0; i < place.value->count; i++) {
        walk->parts[place.depth] = place.value->members[i].key;
        if (too_deep(walk, place.depth + 1) || !walk_flat(walk, (struct walked){place.value->members[i].value, place.depth + 1})) {
            return false;
        }
    }
    return true;
}

static void nested_roots(struct arena *arena, const struct ratchet_leaves *spec, struct text_set *roots)
{
    struct text *names = arena_allocate(arena, (spec->count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < spec->count; i++) {
        if (spec->items[i].path.count > 1) {
            names[count++] = spec->items[i].path.parts[0];
        }
    }
    text_set_build(arena, names, count, roots);
}

bool ratchet_keys_flatten(struct pyaccess access, const struct json_value *table, const struct ratchet_leaves *spec,
                          struct ratchet_leaves *flat)
{
    struct text_set roots;
    struct leaf_walk walk = {access, flat, arena_allocate(access.arena, (DEEPEST_LEVEL + 2) * sizeof(struct text))};
    nested_roots(access.arena, spec, &roots);
    *flat = (struct ratchet_leaves){NULL, 0, 0};
    for (size_t i = 0; i < table->count; i++) {
        struct walked place = {table->members[i].value, 1};
        walk.parts[0] = table->members[i].key;
        if (!text_set_has(&roots, walk.parts[0])) {
            add_leaf(&walk, place, RATCHET_DOWN);
        } else if (!walk_flat(&walk, place)) {
            return false;
        }
    }
    return true;
}

struct key_text {
    struct text text;
    struct ratchet_path path;
};

static int compare_key_texts(const void *left, const void *right)
{
    const struct key_text *first = left;
    const struct key_text *second = right;
    int order = text_compare(first->text, second->text);
    return order != 0 ? order : ratchet_path_compare(first->path, second->path);
}

static bool refuse_same_text(struct pyaccess access, struct text text)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "two different keys are written ");
    buffer_add_text(&message, text);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

bool ratchet_keys_distinct(struct pyaccess access, const struct ratchet_leaves *sets, size_t set_count)
{
    size_t total = 0;
    for (size_t i = 0; i < set_count; i++) {
        total += sets[i].count;
    }
    struct key_text *keys = arena_allocate(access.arena, (total + 1) * sizeof *keys);
    size_t count = 0;
    for (size_t i = 0; i < set_count; i++) {
        for (size_t j = 0; j < sets[i].count; j++) {
            struct ratchet_path path = sets[i].items[j].path;
            keys[count++] = (struct key_text){ratchet_path_text(access.arena, path), path};
        }
    }
    qsort(keys, count, sizeof *keys, compare_key_texts);
    for (size_t i = 1; i < count; i++) {
        if (text_equal(keys[i - 1].text, keys[i].text) && ratchet_path_compare(keys[i - 1].path, keys[i].path) != 0) {
            return refuse_same_text(access, keys[i].text);
        }
    }
    return true;
}
