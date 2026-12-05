#ifndef RIGOR_SCAN_ID_MAP_H
#define RIGOR_SCAN_ID_MAP_H

#include "work.h"

struct id_pair {
    unsigned key;
    unsigned value;
};

struct id_map {
    struct list pairs;
    unsigned *slots;
    size_t slot_count;
};

bool id_map_add(struct arena *arena, struct id_map *map, unsigned key, unsigned value);
bool id_map_has(const struct id_map *map, unsigned key);
unsigned *id_map_value(const struct id_map *map, unsigned key);
unsigned id_map_key(const struct id_map *map, size_t index);
void id_map_add_all(struct arena *arena, struct id_map *map, const struct id_map *other);

#endif
