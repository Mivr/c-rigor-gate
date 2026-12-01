#ifndef RIGOR_PYACCESS_H
#define RIGOR_PYACCESS_H

#include "failure.h"
#include "json.h"

struct pyaccess {
    struct arena *arena;
    struct failure *failure;
};

bool pyaccess_key(struct pyaccess access, const struct json_value *container, const char *key, struct json_value **value);
bool pyaccess_key_text(struct pyaccess access, const struct json_value *container, struct text key, struct json_value **value);
bool pyaccess_items(struct pyaccess access, const struct json_value *iterable, const struct json_value **items);
bool pyaccess_pair(struct pyaccess access, const struct json_value *item, struct json_value **first,
                   struct json_value **second);
bool pyaccess_index(struct pyaccess access, const struct json_value *container, size_t index, struct json_value **value);
bool pyaccess_raise(struct pyaccess access, const char *kind, struct text message);
bool pyaccess_key_error(struct pyaccess access, const struct json_value *key);
bool pyaccess_raise_typed(struct pyaccess access, const char *before, const struct json_value *value, const char *after);
bool pyaccess_no_attribute(struct pyaccess access, const struct json_value *value, const char *name);

#endif
