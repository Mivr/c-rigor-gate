#ifndef RIGOR_NAME_TABLE_H
#define RIGOR_NAME_TABLE_H

#include "json.h"

void name_table_set(struct arena *arena, struct json_value *table, struct text key, struct text value);
bool name_table_add(struct arena *arena, struct json_value *table, struct text key);
size_t name_table_count(struct arena *arena, struct json_value *table, struct text key);

#endif
