#ifndef RIGOR_CATALOG_LOCK_H
#define RIGOR_CATALOG_LOCK_H

#include "json.h"

struct catalog_lock_entry {
    struct text name;
    struct text hash;
};

struct catalog_lock {
    struct text scope;
    struct catalog_lock_entry *entries;
    size_t count;
    struct text head;
};

bool catalog_is_word(struct text word);
bool catalog_lock_parse(struct arena *arena, struct text bytes, struct catalog_lock *lock, struct text *problem);
bool catalog_lock_of_scan(struct arena *arena, const struct json_value *scan, struct catalog_lock *lock, struct text *problem);
struct text catalog_lock_text(struct arena *arena, const struct catalog_lock *lock);
struct text catalog_lock_chain(struct arena *arena, const struct catalog_lock *lock, size_t length);

#endif
