#ifndef RIGOR_JSON_H
#define RIGOR_JSON_H

#include "arena.h"
#include "text.h"

enum json_kind { JSON_NULL, JSON_FALSE, JSON_TRUE, JSON_INTEGER, JSON_FLOAT, JSON_STRING, JSON_ARRAY, JSON_OBJECT };

struct json_value;

struct json_member {
    struct text key;
    struct json_value *value;
};

struct json_value {
    enum json_kind kind;
    unsigned flags;
    long long integer;
    struct text digits;
    double real;
    struct text string;
    struct json_value **items;
    struct json_member *members;
    size_t count;
    size_t capacity;
    size_t *slots;
    size_t slot_capacity;
    size_t indexed;
};

struct json_value *json_new(struct arena *arena, enum json_kind kind);
struct json_value *json_sized(struct arena *arena, enum json_kind kind, size_t capacity);
struct json_value *json_boolean(struct arena *arena, bool truth);
struct json_value *json_integer(struct arena *arena, long long number);
struct json_value *json_float(struct arena *arena, double number);
struct json_value *json_string(struct arena *arena, struct text value);
struct json_value *json_literal(struct arena *arena, const char *value);
void json_append(struct arena *arena, struct json_value *array, struct json_value *item);
void json_put(struct arena *arena, struct json_value *object, struct text key, struct json_value *value);
void json_put_literal(struct arena *arena, struct json_value *object, const char *key, struct json_value *value);
void json_set(struct arena *arena, struct json_value *object, struct text key, struct json_value *value);
void json_set_literal(struct arena *arena, struct json_value *object, const char *key, struct json_value *value);
struct json_value *json_copy_without(struct arena *arena, const struct json_value *object, const char *const *keys, size_t count);
struct json_value *json_get(const struct json_value *object, struct text key);
void json_index_member(struct arena *arena, struct json_value *object);
size_t json_key_hash(struct text key);
struct json_member *json_index_find(const struct json_value *object, struct text key);
void json_clear(struct json_value *object);
struct json_value *json_get_literal(const struct json_value *object, const char *key);
bool json_is_string(const struct json_value *value, const char *literal);
bool json_number_equals(const struct json_value *value, long long number);
int json_member_compare(const void *left, const void *right);
struct json_member *json_sorted_members(struct arena *arena, const struct json_value *object);
bool json_is_truthy(const struct json_value *value);
bool json_is_integer(const struct json_value *value);
bool json_is_string_list(const struct json_value *value);
const char *json_type_name(const struct json_value *value);
void json_put_text(struct arena *arena, struct json_value *object, const char *key, struct text value);

#endif
