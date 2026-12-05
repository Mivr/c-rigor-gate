#include "id_map.h"

#include <string.h>

enum { FIRST_ID_SLOTS = 16 };

static const unsigned id_multiplier = 2654435761u;

static struct id_pair *pairs_of(const struct id_map *map)
{
    return map->pairs.items;
}

static size_t find_slot(const struct id_map *map, unsigned key)
{
    size_t slot = (key * id_multiplier) & (map->slot_count - 1);
    while (map->slots[slot] != 0 && pairs_of(map)[map->slots[slot] - 1].key != key) {
        slot = (slot + 1) & (map->slot_count - 1);
    }
    return slot;
}

static void grow(struct arena *arena, struct id_map *map)
{
    map->slot_count = map->slot_count == 0 ? FIRST_ID_SLOTS : map->slot_count * 2;
    map->slots = arena_allocate(arena, map->slot_count * sizeof *map->slots);
    memset(map->slots, 0, map->slot_count * sizeof *map->slots);
    for (size_t i = 0; i < map->pairs.count; i++) {
        map->slots[find_slot(map, pairs_of(map)[i].key)] = (unsigned)i + 1;
    }
}

bool id_map_add(struct arena *arena, struct id_map *map, unsigned key, unsigned value)
{
    if ((map->pairs.count + 1) * 2 > map->slot_count) {
        grow(arena, map);
    }
    size_t slot = find_slot(map, key);
    if (map->slots[slot] != 0) {
        return false;
    }
    struct id_pair *pair = list_add(arena, &map->pairs, sizeof *pair);
    pair->key = key;
    pair->value = value;
    map->slots[slot] = (unsigned)map->pairs.count;
    return true;
}

unsigned *id_map_value(const struct id_map *map, unsigned key)
{
    if (map->slot_count == 0) {
        return NULL;
    }
    unsigned index = map->slots[find_slot(map, key)];
    return index == 0 ? NULL : &pairs_of(map)[index - 1].value;
}

bool id_map_has(const struct id_map *map, unsigned key)
{
    return id_map_value(map, key) != NULL;
}

unsigned id_map_key(const struct id_map *map, size_t index)
{
    return pairs_of(map)[index].key;
}

void id_map_add_all(struct arena *arena, struct id_map *map, const struct id_map *other)
{
    for (size_t i = 0; i < other->pairs.count; i++) {
        id_map_add(arena, map, id_map_key(other, i), 0);
    }
}
