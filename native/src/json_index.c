#include "json.h"

enum { INDEX_THRESHOLD = 16 };

size_t json_key_hash(struct text key)
{
    size_t hash = 14695981039346656037u;
    for (size_t i = 0; i < key.length; i++) {
        hash = (hash ^ (unsigned char)key.bytes[i]) * 1099511628211u;
    }
    return hash;
}

static void place(struct json_value *object, size_t member)
{
    size_t mask = object->slot_capacity - 1;
    size_t slot = json_key_hash(object->members[member].key) & mask;
    while (object->slots[slot] != 0) {
        if (text_equal(object->members[object->slots[slot] - 1].key, object->members[member].key)) {
            return;
        }
        slot = (slot + 1) & mask;
    }
    object->slots[slot] = member + 1;
}

static void rebuild(struct arena *arena, struct json_value *object)
{
    size_t capacity = INDEX_THRESHOLD * 4;
    while (capacity < object->count * 4) {
        capacity *= 2;
    }
    object->slots = arena_allocate(arena, capacity * sizeof *object->slots);
    for (size_t i = 0; i < capacity; i++) {
        object->slots[i] = 0;
    }
    object->slot_capacity = capacity;
    for (size_t i = 0; i < object->count; i++) {
        place(object, i);
    }
    object->indexed = object->count;
}

void json_index_member(struct arena *arena, struct json_value *object)
{
    if (object->count < INDEX_THRESHOLD) {
        return;
    }
    if (object->slots == NULL || object->indexed + 1 != object->count || object->count * 2 > object->slot_capacity) {
        rebuild(arena, object);
        return;
    }
    place(object, object->count - 1);
    object->indexed = object->count;
}

struct json_member *json_index_find(const struct json_value *object, struct text key)
{
    size_t mask = object->slot_capacity - 1;
    size_t slot = json_key_hash(key) & mask;
    while (object->slots[slot] != 0) {
        struct json_member *member = &object->members[object->slots[slot] - 1];
        if (object->slots[slot] <= object->count && text_equal(member->key, key)) {
            return member;
        }
        slot = (slot + 1) & mask;
    }
    return NULL;
}

void json_clear(struct json_value *object)
{
    object->count = 0;
    object->slots = NULL;
    object->slot_capacity = 0;
    object->indexed = 0;
}
