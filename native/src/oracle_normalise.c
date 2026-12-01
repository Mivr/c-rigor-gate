#include "oracle.h"

#include "json_compact.h"
#include "json_read.h"
#include "pyint.h"

#include <stdlib.h>

enum { WALK_FRAMES = 990 };

struct walk {
    const struct oracle_table *table;
    struct pyaccess access;
};

static bool walk_value(const struct walk *walk, struct json_value *value, size_t depth);

static int compare_field(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, ((const struct oracle_round *)item)->field);
}

static const struct oracle_round *round_of(const struct oracle_table *table, struct text field)
{
    return table->round_count == 0 ? NULL : bsearch(&field, table->rounds, table->round_count, sizeof *table->rounds, compare_field);
}

static struct json_value *rounded(struct arena *arena, const struct json_value *item, long long multiple)
{
    struct json_value *result = json_new(arena, JSON_INTEGER);
    result->digits = pyint_round_up(arena, pyint_digits(arena, item), multiple);
    return result;
}

static bool walk_members(const struct walk *walk, struct json_value *object, size_t depth)
{
    size_t kept = 0;
    for (size_t i = 0; i < object->count; i++) {
        struct json_member member = object->members[i];
        const struct oracle_round *round = round_of(walk->table, member.key);
        if (depth >= WALK_FRAMES) {
            return walk_value(walk, member.value, depth + 1);
        }
        if (round == NULL && text_set_has(&walk->table->dropped, member.key)) {
            continue;
        }
        if (round != NULL && member.value->kind == JSON_INTEGER) {
            member.value = rounded(walk->access.arena, member.value, round->multiple);
        }
        if (!walk_value(walk, member.value, depth + 1)) {
            return false;
        }
        object->members[kept++] = member;
    }
    object->count = kept;
    return true;
}

static bool walk_value(const struct walk *walk, struct json_value *value, size_t depth)
{
    if (depth > WALK_FRAMES) {
        return pyaccess_raise(walk->access, "RecursionError", text_of("maximum recursion depth exceeded"));
    }
    if (value->kind == JSON_OBJECT) {
        return walk_members(walk, value, depth);
    }
    for (size_t i = 0; value->kind == JSON_ARRAY && i < value->count; i++) {
        if (!walk_value(walk, value->items[i], depth + 1)) {
            return false;
        }
    }
    return true;
}

bool oracle_normalise(const struct oracle_table *table, struct pyaccess access, struct text text, struct text *normalised)
{
    struct walk walk = {table, access};
    struct json_value *document = NULL;
    *normalised = text;
    if (table->round_count == 0 && table->dropped.count == 0) {
        return true;
    }
    return json_parse_loose(access.arena, text, &document, access.failure) && walk_value(&walk, document, 1) &&
           json_compact_bytes(access.arena, document, normalised, access.failure);
}
