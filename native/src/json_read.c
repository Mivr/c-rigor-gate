#include "json_read.h"

#include "buffer.h"
#include "json_read_number.h"
#include "json_read_string.h"
#include "json_reader.h"
#include "json_recent.h"
#include "pyrepr.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

enum { PAIRS_HOOK_DEPTH = 2 };

struct keyed_index {
    struct text key;
    size_t index;
};

static int compare_keyed(const void *left, const void *right)
{
    const struct keyed_index *first = left;
    const struct keyed_index *second = right;
    int order = text_compare(first->key, second->key);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static size_t first_repeat(struct keyed_index *keyed, size_t count)
{
    size_t repeat = count;
    for (size_t i = 1; i < count; i++) {
        bool starts_group = i < 2 || !text_equal(keyed[i - 2].key, keyed[i].key);
        if (text_equal(keyed[i - 1].key, keyed[i].key) && starts_group && keyed[i].index < repeat) {
            repeat = keyed[i].index;
        }
    }
    return repeat;
}

static bool check_duplicates(struct json_reader *reader, const struct json_value *object)
{
    struct keyed_index *keyed = arena_allocate(reader->arena, object->count * sizeof *keyed);
    for (size_t i = 0; i < object->count; i++) {
        keyed[i].key = object->members[i].key;
        keyed[i].index = i;
    }
    qsort(keyed, object->count, sizeof *keyed, compare_keyed);
    size_t repeat = first_repeat(keyed, object->count);
    if (repeat == object->count) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "duplicate JSON key: ");
    pyrepr_text(&message, object->members[repeat].key);
    return failure_raise(reader->failure, "ValueError", buffer_text(&message));
}

static enum read_outcome read_value(struct json_reader *reader, struct json_value **value);

static bool expect_value(struct json_reader *reader, struct json_value **value)
{
    enum read_outcome outcome = read_value(reader, value);
    if (outcome == READ_NOTHING) {
        return json_reader_error(reader, "Expecting value", reader->offset);
    }
    return outcome == READ_DONE;
}

static void put_member(struct json_reader *reader, struct json_value *object, struct text key, struct json_value *value)
{
    if (reader->loose) {
        json_set(reader->arena, object, key, value);
    } else {
        json_put(reader->arena, object, key, value);
    }
}

static bool read_member(struct json_reader *reader, struct json_value *object)
{
    struct text key;
    struct json_value *value = NULL;
    if (!json_reader_looking_at(reader, '"')) {
        return json_reader_error(reader, "Expecting property name enclosed in double quotes", reader->offset);
    }
    if (!json_read_string(reader, &key)) {
        return false;
    }
    json_reader_skip_space(reader);
    if (!json_reader_looking_at(reader, ':')) {
        return json_reader_error(reader, "Expecting ':' delimiter", reader->offset);
    }
    reader->offset++;
    json_reader_skip_space(reader);
    if (!expect_value(reader, &value)) {
        return false;
    }
    put_member(reader, object, key, value);
    return true;
}

static bool next_separator(struct json_reader *reader, char closing, bool *closed)
{
    json_reader_skip_space(reader);
    *closed = json_reader_looking_at(reader, closing);
    if (*closed) {
        reader->offset++;
        return true;
    }
    if (!json_reader_looking_at(reader, ',')) {
        return json_reader_error(reader, "Expecting ',' delimiter", reader->offset);
    }
    reader->offset++;
    json_reader_skip_space(reader);
    return true;
}

static bool call_pairs_hook(struct json_reader *reader, struct json_value *object)
{
    if (reader->depth + reader->hook_depth > JSON_MAX_DEPTH) {
        return failure_raise(reader->failure, "RecursionError", text_of("maximum recursion depth exceeded"));
    }
    return reader->loose || check_duplicates(reader, object);
}

static bool read_object_members(struct json_reader *reader, struct json_value *object)
{
    bool closed = json_reader_looking_at(reader, '}');
    if (closed) {
        reader->offset++;
    }
    while (!closed) {
        if (!read_member(reader, object) || !next_separator(reader, '}', &closed)) {
            return false;
        }
    }
    return call_pairs_hook(reader, object);
}

static bool read_array_items(struct json_reader *reader, struct json_value *array)
{
    bool closed = json_reader_looking_at(reader, ']');
    if (closed) {
        reader->offset++;
    }
    while (!closed) {
        struct json_value *item = NULL;
        if (!expect_value(reader, &item)) {
            return false;
        }
        json_append(reader->arena, array, item);
        if (!next_separator(reader, ']', &closed)) {
            return false;
        }
    }
    return true;
}

static enum read_outcome read_container(struct json_reader *reader, struct json_value **value)
{
    bool is_object = json_reader_looking_at(reader, '{');
    if (reader->depth >= JSON_MAX_DEPTH) {
        const char *message = is_object ? "maximum recursion depth exceeded while decoding a JSON object from a unicode string"
                                        : "maximum recursion depth exceeded while decoding a JSON array from a unicode string";
        failure_raise(reader->failure, "RecursionError", text_of(message));
        return READ_FAILED;
    }
    reader->depth++;
    reader->offset++;
    json_reader_skip_space(reader);
    *value = json_new(reader->arena, is_object ? JSON_OBJECT : JSON_ARRAY);
    bool done = is_object ? read_object_members(reader, *value) : read_array_items(reader, *value);
    reader->depth--;
    return done ? READ_DONE : READ_FAILED;
}

static enum read_outcome read_string_value(struct json_reader *reader, struct json_value **value)
{
    struct text string;
    if (!json_read_string(reader, &string)) {
        return READ_FAILED;
    }
    *value = json_string(reader->arena, string);
    return READ_DONE;
}

static enum read_outcome read_any(struct json_reader *reader, struct json_value **value)
{
    if (json_reader_at_end(reader)) {
        return READ_NOTHING;
    }
    char first = reader->input.bytes[reader->offset];
    if (first == '"') {
        return read_string_value(reader, value);
    }
    if (first == '{' || first == '[') {
        return read_container(reader, value);
    }
    return json_read_scalar(reader, value);
}

static enum read_outcome read_value(struct json_reader *reader, struct json_value **value)
{
    enum read_outcome outcome = read_any(reader, value);
    if (outcome == READ_DONE && reader->recent != NULL) {
        *value = json_recent_value(reader->arena, reader->recent, *value);
    }
    return outcome;
}

static bool read_document(struct json_reader *reader, struct json_value **result)
{
    json_reader_skip_space(reader);
    if (!expect_value(reader, result)) {
        return false;
    }
    json_reader_skip_space(reader);
    return json_reader_at_end(reader) || json_reader_error(reader, "Extra data", reader->offset);
}

static bool starts_with_mark(struct text input)
{
    return input.length >= 3 && memcmp(input.bytes, "\xEF\xBB\xBF", 3) == 0;
}

static bool parse_document(struct json_reader *reader, struct json_value **result)
{
    if (!utf8_require_valid(reader->arena, reader->input, reader->failure)) {
        return false;
    }
    if (starts_with_mark(reader->input)) {
        return json_reader_error(reader, "Unexpected UTF-8 BOM (decode using utf-8-sig)", 0);
    }
    return read_document(reader, result);
}

bool json_parse(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct json_reader reader = {arena, input, 0, 0, failure, false, NULL, PAIRS_HOOK_DEPTH};
    return parse_document(&reader, result);
}

bool json_parse_loose(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct json_reader reader = {arena, input, 0, 0, failure, true, NULL, 0};
    return parse_document(&reader, result);
}

bool json_parse_hooked(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct json_reader reader = {arena, input, 0, 0, failure, true, NULL, PAIRS_HOOK_DEPTH};
    return parse_document(&reader, result);
}

static bool parse_bytes(struct json_reader *reader, struct json_value **result)
{
    size_t skipped = starts_with_mark(reader->input) ? 3 : 0;
    reader->input = (struct text){reader->input.bytes + skipped, reader->input.length - skipped};
    return utf8_require_valid(reader->arena, reader->input, reader->failure) && read_document(reader, result);
}

bool json_parse_loose_bytes(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct json_reader reader = {arena, input, 0, 0, failure, true, NULL, 0};
    return parse_bytes(&reader, result);
}

bool json_parse_shared_bytes(struct arena *arena, struct text input, const struct json_value **result, struct failure *failure)
{
    struct json_reader reader = {arena, input, 0, 0, failure, true, json_recent_open(arena), 0};
    struct json_value *value = NULL;
    bool parsed = parse_bytes(&reader, &value);
    *result = value;
    return parsed;
}
