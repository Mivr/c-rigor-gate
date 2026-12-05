#include "pycheck.h"

#include "pyint.h"
#include "pyrepr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SKIP_LIMIT = 255, SKIP_BYTES = 256 };
enum { FLOAT_DIGITS_CAPACITY = 312 };

static const double two_to_the_63 = 9223372036854775808.0;

void pycheck_texts(struct buffer *out, const struct text *items, size_t count)
{
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(out, i > 0 ? ", " : "");
        pyrepr_text(out, items[i]);
    }
    buffer_add_byte(out, ']');
}

static int compare_names(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

void pycheck_sorted_names(struct buffer *out, struct name_list names)
{
    const char **sorted = arena_allocate(out->arena, (names.count + 1) * sizeof *sorted);
    struct text *items = arena_allocate(out->arena, (names.count + 1) * sizeof *items);
    for (size_t i = 0; i < names.count; i++) {
        sorted[i] = names.names[i];
    }
    qsort(sorted, names.count, sizeof *sorted, compare_names);
    for (size_t i = 0; i < names.count; i++) {
        items[i] = text_of(sorted[i]);
    }
    pycheck_texts(out, items, names.count);
}

static void fill_skips(unsigned char skips[SKIP_BYTES], struct text needle)
{
    memset(skips, (int)(needle.length < SKIP_LIMIT ? needle.length : SKIP_LIMIT), SKIP_BYTES);
    size_t first = needle.length > SKIP_LIMIT ? needle.length - SKIP_LIMIT : 0;
    for (size_t i = first; i + 1 < needle.length; i++) {
        skips[(unsigned char)needle.bytes[i]] = (unsigned char)(needle.length - 1 - i);
    }
}

static bool has_substring(struct text haystack, struct text needle)
{
    if (needle.length == 0 || needle.length > haystack.length) {
        return needle.length == 0;
    }
    unsigned char skips[SKIP_BYTES];
    fill_skips(skips, needle);
    char last = needle.bytes[needle.length - 1];
    size_t end = needle.length - 1;
    while (end < haystack.length) {
        char current = haystack.bytes[end];
        if (current == last && memcmp(haystack.bytes + end + 1 - needle.length, needle.bytes, needle.length) == 0) {
            return true;
        }
        end += skips[(unsigned char)current];
    }
    return false;
}

static bool list_has_string(const struct json_value *list, struct text key)
{
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i]->kind == JSON_STRING && text_equal(list->items[i]->string, key)) {
            return true;
        }
    }
    return false;
}

bool pycheck_contains(struct pyaccess access, const struct json_value *container, const char *key, bool *found)
{
    return pycheck_contains_text(access, container, text_of(key), found);
}

bool pycheck_contains_text(struct pyaccess access, const struct json_value *container, struct text key, bool *found)
{
    if (container->kind == JSON_OBJECT) {
        *found = json_get(container, key) != NULL;
    } else if (container->kind == JSON_ARRAY) {
        *found = list_has_string(container, key);
    } else if (container->kind == JSON_STRING) {
        *found = has_substring(container->string, key);
    } else {
        struct buffer message;
        buffer_start(&message, access.arena);
        buffer_add_string(&message, "argument of type '");
        buffer_add_string(&message, json_type_name(container));
        buffer_add_string(&message, "' is not iterable");
        return pyaccess_raise(access, "TypeError", buffer_text(&message));
    }
    return true;
}

bool pycheck_name_in(struct text name, struct name_list names)
{
    for (size_t i = 0; i < names.count; i++) {
        if (text_is(name, names.names[i])) {
            return true;
        }
    }
    return false;
}

bool pycheck_only_keys(const struct json_value *object, struct name_list names)
{
    if (object == NULL || object->kind != JSON_OBJECT) {
        return false;
    }
    for (size_t i = 0; i < object->count; i++) {
        if (!pycheck_name_in(object->members[i].key, names)) {
            return false;
        }
    }
    return true;
}

bool pycheck_exact_keys(const struct json_value *object, struct name_list names)
{
    if (!pycheck_only_keys(object, names)) {
        return false;
    }
    for (size_t i = 0; i < names.count; i++) {
        if (json_get_literal(object, names.names[i]) == NULL) {
            return false;
        }
    }
    return true;
}

static bool is_negative(const struct json_value *value)
{
    return value->digits.length > 0 ? value->digits.bytes[0] == '-' : value->integer < 0;
}

bool json_is_natural(const struct json_value *value)
{
    return value->kind == JSON_INTEGER && !is_negative(value);
}

static int compare_big(const struct json_value *left, const struct json_value *right)
{
    bool left_negative = is_negative(left);
    if (left_negative != is_negative(right)) {
        return left_negative ? -1 : 1;
    }
    if (left->digits.length == 0 || right->digits.length == 0) {
        int order = left->digits.length == 0 ? -1 : 1;
        return left_negative ? -order : order;
    }
    int order = pyint_compare(left->digits, right->digits);
    return left_negative ? -order : order;
}

int json_integer_compare(const struct json_value *left, const struct json_value *right)
{
    if (left->digits.length == 0 && right->digits.length == 0) {
        return (left->integer > right->integer) - (left->integer < right->integer);
    }
    return compare_big(left, right);
}

enum pycheck_names pycheck_names(struct arena *arena, const struct json_value *value, const struct regex *pattern,
                                 struct text_set *set)
{
    bool valid = value != NULL && value->kind == JSON_ARRAY;
    size_t count = valid ? value->count : 0;
    struct text *items = arena_allocate(arena, (count + 1) * sizeof *items);
    for (size_t i = 0; valid && i < count; i++) {
        valid = value->items[i]->kind == JSON_STRING && regex_fullmatch(pattern, value->items[i]->string);
        items[i] = valid ? value->items[i]->string : text_of("");
    }
    if (!valid) {
        return PYCHECK_NAMES_INVALID;
    }
    return text_set_build(arena, items, count, set) ? PYCHECK_NAMES_VALID : PYCHECK_NAMES_DUPLICATED;
}

static int compare_big_to_float(const struct json_value *big, double real)
{
    if (isnan(real) || isinf(real)) {
        return isnan(real) ? 0 : real > 0 ? -1 : 1;
    }
    if (fabs(real) < two_to_the_63 || real == -two_to_the_63) {
        return is_negative(big) ? -1 : 1;
    }
    char digits[FLOAT_DIGITS_CAPACITY];
    int length = snprintf(digits, sizeof digits, "%.0f", real);
    struct json_value whole = {.kind = JSON_INTEGER, .digits = {digits, (size_t)length}};
    return json_integer_compare(big, &whole);
}

static bool is_big(const struct json_value *value)
{
    return value->kind == JSON_INTEGER && value->digits.length > 0;
}

static long double small_number(const struct json_value *value)
{
    if (value->kind == JSON_FLOAT) {
        return (long double)value->real;
    }
    return value->kind == JSON_INTEGER ? (long double)value->integer : value->kind == JSON_TRUE ? 1.0L : 0.0L;
}

int pycheck_number_compare(const struct json_value *left, const struct json_value *right)
{
    if (left->kind == JSON_INTEGER && right->kind == JSON_INTEGER) {
        return json_integer_compare(left, right);
    }
    if (is_big(left) || is_big(right)) {
        const struct json_value *other = is_big(left) ? right : left;
        int order = compare_big_to_float(is_big(left) ? left : right, (double)small_number(other));
        return is_big(left) ? order : -order;
    }
    long double first = small_number(left);
    long double second = small_number(right);
    return (first > second) - (first < second);
}

bool json_natural_below(const struct json_value *natural, long long limit)
{
    return natural->digits.length == 0 && natural->integer < limit;
}
