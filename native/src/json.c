#include "json.h"

#include <stdlib.h>
#include <string.h>

enum { JSON_FIRST_CAPACITY = 4 };

struct json_value *json_new(struct arena *arena, enum json_kind kind)
{
    struct json_value *value = arena_allocate(arena, sizeof *value);
    memset(value, 0, sizeof *value);
    value->kind = kind;
    value->string = text_of("");
    value->digits = text_of("");
    return value;
}

struct json_value *json_sized(struct arena *arena, enum json_kind kind, size_t capacity)
{
    struct json_value *value = json_new(arena, kind);
    size_t element_size = kind == JSON_ARRAY ? sizeof *value->items : sizeof *value->members;
    void *storage = capacity > 0 ? arena_allocate(arena, capacity * element_size) : NULL;
    if (kind == JSON_ARRAY) {
        value->items = storage;
    } else {
        value->members = storage;
    }
    value->capacity = capacity;
    return value;
}

struct json_value *json_boolean(struct arena *arena, bool truth)
{
    return json_new(arena, truth ? JSON_TRUE : JSON_FALSE);
}

struct json_value *json_integer(struct arena *arena, long long number)
{
    struct json_value *value = json_new(arena, JSON_INTEGER);
    value->integer = number;
    return value;
}

struct json_value *json_float(struct arena *arena, double number)
{
    struct json_value *value = json_new(arena, JSON_FLOAT);
    value->real = number;
    return value;
}

struct json_value *json_string(struct arena *arena, struct text string)
{
    struct json_value *value = json_new(arena, JSON_STRING);
    value->string = string;
    return value;
}

struct json_value *json_literal(struct arena *arena, const char *string)
{
    return json_string(arena, text_of(string));
}

static void grow(struct arena *arena, struct json_value *container, size_t element_size)
{
    size_t capacity = container->capacity == 0 ? JSON_FIRST_CAPACITY : container->capacity * 2;
    void *old = container->kind == JSON_ARRAY ? (void *)container->items : (void *)container->members;
    size_t held = container->capacity * element_size;
    if (container->capacity > 0 && arena_resize(arena, old, held, held + element_size)) {
        container->capacity++;
        return;
    }
    void *fresh = arena_allocate(arena, capacity * element_size);
    if (container->count > 0) {
        memcpy(fresh, old, container->count * element_size);
    }
    if (container->kind == JSON_ARRAY) {
        container->items = fresh;
    } else {
        container->members = fresh;
    }
    container->capacity = capacity;
}

void json_append(struct arena *arena, struct json_value *array, struct json_value *item)
{
    if (array->count == array->capacity) {
        grow(arena, array, sizeof *array->items);
    }
    array->items[array->count++] = item;
}

void json_put(struct arena *arena, struct json_value *object, struct text key, struct json_value *value)
{
    if (object->count == object->capacity) {
        grow(arena, object, sizeof *object->members);
    }
    object->members[object->count].key = key;
    object->members[object->count].value = value;
    object->count++;
    json_index_member(arena, object);
}

void json_put_literal(struct arena *arena, struct json_value *object, const char *key, struct json_value *value)
{
    json_put(arena, object, text_of(key), value);
}

static struct json_member *find_member(const struct json_value *object, struct text key)
{
    if (object->slots != NULL && object->indexed == object->count) {
        return json_index_find(object, key);
    }
    for (size_t i = 0; i < object->count; i++) {
        if (text_equal(object->members[i].key, key)) {
            return &object->members[i];
        }
    }
    return NULL;
}

void json_set(struct arena *arena, struct json_value *object, struct text key, struct json_value *value)
{
    struct json_member *member = find_member(object, key);
    if (member == NULL) {
        json_put(arena, object, key, value);
        return;
    }
    member->value = value;
}

void json_set_literal(struct arena *arena, struct json_value *object, const char *key, struct json_value *value)
{
    json_set(arena, object, text_of(key), value);
}

static bool is_listed(struct text key, const char *const *keys, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(key, keys[i])) {
            return true;
        }
    }
    return false;
}

struct json_value *json_copy_without(struct arena *arena, const struct json_value *object, const char *const *keys, size_t count)
{
    struct json_value *copy = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < object->count; i++) {
        if (!is_listed(object->members[i].key, keys, count)) {
            json_put(arena, copy, object->members[i].key, object->members[i].value);
        }
    }
    return copy;
}

struct json_value *json_get(const struct json_value *object, struct text key)
{
    const struct json_member *member = object != NULL && object->kind == JSON_OBJECT ? find_member(object, key) : NULL;
    return member != NULL ? member->value : NULL;
}

struct json_value *json_get_literal(const struct json_value *object, const char *key)
{
    return json_get(object, text_of(key));
}

bool json_is_string(const struct json_value *value, const char *literal)
{
    return value != NULL && value->kind == JSON_STRING && text_is(value->string, literal);
}

bool json_number_equals(const struct json_value *value, long long number)
{
    switch (value->kind) {
    case JSON_FALSE:
        return number == 0;
    case JSON_TRUE:
        return number == 1;
    case JSON_INTEGER:
        return value->digits.length == 0 && value->integer == number;
    case JSON_FLOAT:
        return value->real == (double)number;
    default:
        return false;
    }
}

bool json_is_truthy(const struct json_value *value)
{
    switch (value->kind) {
    case JSON_NULL:
    case JSON_FALSE:
        return false;
    case JSON_INTEGER:
        return value->digits.length > 0 || value->integer != 0;
    case JSON_FLOAT:
        return value->real != 0.0;
    case JSON_STRING:
        return value->string.length > 0;
    case JSON_ARRAY:
    case JSON_OBJECT:
        return value->count > 0;
    default:
        return true;
    }
}

bool json_is_integer(const struct json_value *value)
{
    return value->kind == JSON_INTEGER;
}

bool json_is_string_list(const struct json_value *value)
{
    if (value->kind != JSON_ARRAY) {
        return false;
    }
    for (size_t i = 0; i < value->count; i++) {
        if (value->items[i]->kind != JSON_STRING) {
            return false;
        }
    }
    return true;
}

const char *json_type_name(const struct json_value *value)
{
    static const char *const names[] = {"NoneType", "bool", "bool", "int", "float", "str", "list", "dict"};
    return names[value->kind];
}

int json_member_compare(const void *left, const void *right)
{
    return text_compare(((const struct json_member *)left)->key, ((const struct json_member *)right)->key);
}

struct json_member *json_sorted_members(struct arena *arena, const struct json_value *object)
{
    struct json_member *sorted = arena_allocate(arena, (object->count + 1) * sizeof *sorted);
    if (object->count > 0) {
        memcpy(sorted, object->members, object->count * sizeof *sorted);
    }
    qsort(sorted, object->count, sizeof *sorted, json_member_compare);
    return sorted;
}

void json_put_text(struct arena *arena, struct json_value *object, const char *key, struct text value)
{
    json_put_literal(arena, object, key, json_string(arena, value));
}
