#include "toml_flags.h"

enum { RECURSIVE_SHIFT = 4 };

void toml_flags_start(struct toml_flags *flags, struct arena *arena)
{
    flags->arena = arena;
    flags->root = json_new(arena, JSON_OBJECT);
    flags->pending = json_new(arena, JSON_ARRAY);
}

static struct json_value *child(struct toml_flags *flags, struct json_value *node, struct text name)
{
    struct json_value *found = json_get(node, name);
    if (found == NULL) {
        found = json_new(flags->arena, JSON_OBJECT);
        json_put(flags->arena, node, name, found);
    }
    return found;
}

bool toml_flags_is(const struct toml_flags *flags, struct toml_key key, enum toml_flag flag)
{
    if (key.count == 0) {
        return false;
    }
    const struct json_value *node = flags->root;
    for (size_t i = 0; i + 1 < key.count; i++) {
        node = json_get(node, key.parts[i]);
        if (node == NULL) {
            return false;
        }
        if (node->flags & ((unsigned)flag << RECURSIVE_SHIFT)) {
            return true;
        }
    }
    node = json_get(node, key.parts[key.count - 1]);
    return node != NULL && (node->flags & ((unsigned)flag | ((unsigned)flag << RECURSIVE_SHIFT))) != 0;
}

void toml_flags_set(struct toml_flags *flags, struct toml_key key, enum toml_flag flag, bool recursive)
{
    struct json_value *node = flags->root;
    for (size_t i = 0; i < key.count; i++) {
        node = child(flags, node, key.parts[i]);
    }
    node->flags |= recursive ? (unsigned)flag << RECURSIVE_SHIFT : (unsigned)flag;
}

void toml_flags_unset_all(struct toml_flags *flags, struct toml_key key)
{
    struct json_value *node = flags->root;
    for (size_t i = 0; i < key.count && node != NULL; i++) {
        node = json_get(node, key.parts[i]);
    }
    if (node != NULL) {
        node->flags = 0;
        json_clear(node);
    }
}

void toml_flags_add_pending(struct toml_flags *flags, struct toml_key key, enum toml_flag flag)
{
    struct json_value *entry = json_new(flags->arena, JSON_ARRAY);
    for (size_t i = 0; i < key.count; i++) {
        json_append(flags->arena, entry, json_string(flags->arena, key.parts[i]));
    }
    entry->flags = (unsigned)flag;
    json_append(flags->arena, flags->pending, entry);
}

void toml_flags_finalize_pending(struct toml_flags *flags)
{
    for (size_t i = 0; i < flags->pending->count; i++) {
        struct json_value *entry = flags->pending->items[i];
        struct toml_key key = {arena_allocate(flags->arena, (entry->count + 1) * sizeof(struct text)), entry->count};
        for (size_t j = 0; j < entry->count; j++) {
            key.parts[j] = entry->items[j]->string;
        }
        toml_flags_set(flags, key, (enum toml_flag)entry->flags, false);
    }
    flags->pending->count = 0;
}
