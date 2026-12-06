#ifndef RIGOR_CATALOG_LOCK_H
#define RIGOR_CATALOG_LOCK_H

#include "json.h"

struct catalog_lock_range {
    bool record;
    struct text field;
    struct text low;
    struct text high;
};

struct catalog_lock_entry {
    struct text name;
    struct text hash;
    struct catalog_lock_range *ranges;
    size_t range_count;
};

struct catalog_lock {
    struct text name;
    struct text scope;
    struct catalog_lock_entry *entries;
    size_t count;
    struct text head;
};

bool catalog_is_name(struct text name);
bool catalog_is_signed(struct text word);
bool catalog_lock_parse(struct arena *arena, struct text bytes, struct catalog_lock *lock, struct text *problem);
bool catalog_lock_of_scan(struct arena *arena, const struct json_value *scan, struct catalog_lock *lock, struct text *problem);
struct text catalog_lock_text(struct arena *arena, const struct catalog_lock *lock);
struct text catalog_lock_chain(struct arena *arena, const struct catalog_lock *lock, size_t length);
int catalog_signed_compare(struct text left, struct text right);

#endif
