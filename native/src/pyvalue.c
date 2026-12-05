#include "pyvalue.h"

#include "buffer.h"
#include "pycheck.h"

#include <math.h>

bool pyvalue_is_number(const struct json_value *value)
{
    return value->kind == JSON_INTEGER || value->kind == JSON_FLOAT || value->kind == JSON_TRUE || value->kind == JSON_FALSE;
}

bool pyvalue_is_nan(const struct json_value *value)
{
    return value->kind == JSON_FLOAT && isnan(value->real);
}

static bool members_equal(const struct json_value *left, const struct json_value *right)
{
    if (left->count != right->count) {
        return false;
    }
    for (size_t i = 0; i < left->count; i++) {
        const struct json_value *other = left->kind == JSON_ARRAY ? right->items[i] : json_get(right, left->members[i].key);
        const struct json_value *mine = left->kind == JSON_ARRAY ? left->items[i] : left->members[i].value;
        if (other == NULL || !pyvalue_equal(mine, other)) {
            return false;
        }
    }
    return true;
}

bool pyvalue_equal(const struct json_value *left, const struct json_value *right)
{
    if (pyvalue_is_nan(left) || pyvalue_is_nan(right)) {
        return pyvalue_is_nan(left) && pyvalue_is_nan(right);
    }
    if (pyvalue_is_number(left) && pyvalue_is_number(right)) {
        return pycheck_number_compare(left, right) == 0;
    }
    if (left->kind != right->kind) {
        return false;
    }
    if (left->kind == JSON_STRING) {
        return text_equal(left->string, right->string);
    }
    return left->kind == JSON_NULL || members_equal(left, right);
}

bool pyvalue_hashable(struct pyaccess access, const struct json_value *value)
{
    if (value->kind == JSON_ARRAY || value->kind == JSON_OBJECT) {
        return pyaccess_raise_typed(access, "unhashable type: '", value, "'");
    }
    return true;
}

bool pyvalue_hashable_items(struct pyaccess access, const struct json_value *iterable, const struct json_value **items)
{
    if (!pyaccess_items(access, iterable, items)) {
        return false;
    }
    for (size_t i = 0; i < (*items)->count; i++) {
        if (!pyvalue_hashable(access, (*items)->items[i])) {
            return false;
        }
    }
    return true;
}

bool pyvalue_contains(struct pyaccess access, const struct json_value *container, const struct json_value *value, bool *found)
{
    *found = false;
    if (value->kind == JSON_STRING) {
        return pycheck_contains_text(access, container, value->string, found);
    }
    if (container->kind == JSON_STRING) {
        return pyaccess_raise_typed(access, "'in <string>' requires string as left operand, not ", value, "");
    }
    if (container->kind == JSON_OBJECT) {
        return pyvalue_hashable(access, value);
    }
    if (container->kind != JSON_ARRAY) {
        return pyaccess_raise_typed(access, "argument of type '", container, "' is not iterable");
    }
    for (size_t i = 0; i < container->count && !*found; i++) {
        *found = pyvalue_equal(container->items[i], value);
    }
    return true;
}
