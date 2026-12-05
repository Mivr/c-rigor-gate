#include "name_table.h"

void name_table_set(struct arena *arena, struct json_value *table, struct text key, struct text value)
{
    struct json_value *known = json_get(table, key);
    if (known == NULL) {
        json_put(arena, table, key, json_string(arena, value));
    } else {
        known->string = value;
    }
}

bool name_table_add(struct arena *arena, struct json_value *table, struct text key)
{
    if (json_get(table, key) != NULL) {
        return false;
    }
    json_put(arena, table, key, json_boolean(arena, true));
    return true;
}

size_t name_table_count(struct arena *arena, struct json_value *table, struct text key)
{
    struct json_value *count = json_get(table, key);
    if (count == NULL) {
        count = json_integer(arena, 0);
        json_put(arena, table, key, count);
    }
    return (size_t)count->integer++;
}
