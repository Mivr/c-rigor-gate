#include "json_recent.h"

enum { RECENT_VALUES = 1 << 14 };

struct json_value **json_recent_open(struct arena *arena)
{
    struct json_value **recent = arena_allocate(arena, RECENT_VALUES * sizeof *recent);
    for (size_t i = 0; i < RECENT_VALUES; i++) {
        recent[i] = NULL;
    }
    return recent;
}

static bool can_share(const struct json_value *value)
{
    return value->kind == JSON_STRING || (value->kind == JSON_INTEGER && value->digits.length == 0);
}

static bool is_same(const struct json_value *left, const struct json_value *right)
{
    return left->kind == right->kind && left->integer == right->integer && text_equal(left->string, right->string);
}

struct json_value *json_recent_value(struct arena *arena, struct json_value **recent, struct json_value *value)
{
    if (!can_share(value)) {
        return value;
    }
    size_t hash = value->kind == JSON_STRING ? json_key_hash(value->string) : (size_t)value->integer;
    struct json_value **slot = &recent[hash % RECENT_VALUES];
    if (*slot == NULL || !is_same(*slot, value)) {
        *slot = value;
    } else {
        arena_resize(arena, value, sizeof *value, 0);
    }
    return *slot;
}
