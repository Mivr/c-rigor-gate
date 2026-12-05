#include "toml_nest.h"

#include <string.h>

struct json_value *toml_nest(struct arena *arena, struct json_value *root, struct toml_key key, bool through_lists)
{
    struct json_value *container = root;
    for (size_t i = 0; i < key.count; i++) {
        struct json_value *next = json_get(container, key.parts[i]);
        if (next == NULL) {
            next = json_new(arena, JSON_OBJECT);
            json_put(arena, container, key.parts[i], next);
        }
        if (through_lists && next->kind == JSON_ARRAY && next->count > 0) {
            next = next->items[next->count - 1];
        }
        if (next->kind != JSON_OBJECT) {
            return NULL;
        }
        container = next;
    }
    return container;
}

bool toml_append_nest(struct arena *arena, struct json_value *root, struct toml_key key)
{
    struct toml_key parent = {key.parts, key.count - 1};
    struct json_value *container = toml_nest(arena, root, parent, true);
    if (container == NULL) {
        return false;
    }
    struct json_value *list = json_get(container, key.parts[key.count - 1]);
    if (list == NULL) {
        list = json_new(arena, JSON_ARRAY);
        json_put(arena, container, key.parts[key.count - 1], list);
    } else if (list->kind != JSON_ARRAY) {
        return false;
    }
    json_append(arena, list, json_new(arena, JSON_OBJECT));
    return true;
}

struct toml_key toml_key_join(struct arena *arena, struct toml_key head, struct toml_key tail, size_t tail_count)
{
    struct toml_key joined = {arena_allocate(arena, (head.count + tail_count + 1) * sizeof(struct text)), 0};
    for (size_t i = 0; i < head.count; i++) {
        joined.parts[joined.count++] = head.parts[i];
    }
    for (size_t i = 0; i < tail_count; i++) {
        joined.parts[joined.count++] = tail.parts[i];
    }
    return joined;
}
