#include "fact_rows.h"

#include <stdlib.h>
#include <string.h>

struct row {
    struct text key;
    size_t order_length;
    size_t place;
    struct json_value *value;
};

enum { LINE_BYTES = 8, BYTE_BITS = 8 };

void row_key_start(struct row_key *key, struct arena *arena)
{
    buffer_start(&key->bytes, arena);
    key->order_length = 0;
}

void row_key_text(struct row_key *key, struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        buffer_add_byte(&key->bytes, value.bytes[i]);
        if (value.bytes[i] == '\0') {
            buffer_add(&key->bytes, "\xFF", 1);
        }
    }
    buffer_add(&key->bytes, "\0\1", 2);
}

void row_key_line(struct row_key *key, long long line)
{
    unsigned long long number = (unsigned long long)(line + 1);
    for (int i = LINE_BYTES - 1; i >= 0; i--) {
        buffer_add_byte(&key->bytes, (char)(unsigned char)(number >> (i * BYTE_BITS)));
    }
}

void row_key_order_ends(struct row_key *key)
{
    key->order_length = key->bytes.length;
}

void fact_rows_add(struct fact_rows *facts, const struct row_key *key, struct json_value *value)
{
    struct row *row = list_add(facts->arena, &facts->rows, sizeof *row);
    row->key = buffer_text(&key->bytes);
    row->order_length = key->order_length;
    row->place = facts->rows.count;
    row->value = value;
}

static int by_place(const struct row *left, const struct row *right)
{
    return (left->place > right->place) - (left->place < right->place);
}

static int compare_whole(const void *left, const void *right)
{
    const struct row *first = left;
    const struct row *second = right;
    int order = text_compare(first->key, second->key);
    return order != 0 ? order : by_place(first, second);
}

static int compare_order(const void *left, const void *right)
{
    const struct row *first = left;
    const struct row *second = right;
    struct text first_key = {first->key.bytes, first->order_length};
    struct text second_key = {second->key.bytes, second->order_length};
    int order = text_compare(first_key, second_key);
    return order != 0 ? order : by_place(first, second);
}

static struct row *copied_rows(const struct fact_rows *facts)
{
    struct row *rows = arena_allocate(facts->arena, facts->rows.count * sizeof *rows);
    if (facts->rows.count > 0) {
        memcpy(rows, facts->rows.items, facts->rows.count * sizeof *rows);
    }
    return rows;
}

static struct json_value *ordered_json(struct arena *arena, struct row *rows, size_t count)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    if (count > 1) {
        qsort(rows, count, sizeof *rows, compare_order);
    }
    for (size_t i = 0; i < count; i++) {
        json_append(arena, array, rows[i].value);
    }
    return array;
}

struct json_value *fact_rows_json(const struct fact_rows *facts)
{
    return ordered_json(facts->arena, copied_rows(facts), facts->rows.count);
}

struct json_value *fact_rows_unique_json(const struct fact_rows *facts)
{
    struct row *rows = copied_rows(facts);
    size_t kept = 0;
    if (facts->rows.count > 1) {
        qsort(rows, facts->rows.count, sizeof *rows, compare_whole);
    }
    for (size_t i = 0; i < facts->rows.count; i++) {
        if (kept == 0 || !text_equal(rows[kept - 1].key, rows[i].key)) {
            rows[kept++] = rows[i];
        }
    }
    return ordered_json(facts->arena, rows, kept);
}

struct json_value *line_json(struct arena *arena, long long line)
{
    return line < 0 ? json_new(arena, JSON_NULL) : json_integer(arena, line);
}
