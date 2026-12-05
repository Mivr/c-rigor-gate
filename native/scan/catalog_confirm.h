#ifndef RIGOR_SCAN_CATALOG_CONFIRM_H
#define RIGOR_SCAN_CATALOG_CONFIRM_H

#include "json.h"
#include "work.h"

struct confirm {
    struct arena *arena;
    struct buffer out;
    bool broken;
};

struct confirm_layout {
    struct text type;
    struct text owner;
};

struct text confirm_string(struct confirm *confirm, const struct json_value *object, const char *key);
long long confirm_integer(struct confirm *confirm, const struct json_value *object, const char *key);
const struct json_value *confirm_array(struct confirm *confirm, const struct json_value *object, const char *key);
void confirm_assert(struct confirm *confirm, struct text expression, const char *what, struct text name);
void confirm_entry(struct confirm *confirm, const struct json_value *entry);
void confirm_fields(struct confirm *confirm, struct confirm_layout layout, const struct json_value *fields);
void confirm_tail(struct confirm *confirm, struct confirm_layout layout, const struct json_value *tail, struct text record);
bool confirm_text(struct work work, const struct json_value *scan, struct text source, struct text *checked);

#endif
