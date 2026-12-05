#include "toml_value.h"

#include "buffer.h"
#include "pyrepr.h"
#include "toml_flags.h"
#include "toml_nest.h"
#include "toml_number.h"
#include "toml_string.h"

enum { KEY_FIRST_CAPACITY = 4, MAX_KEY_PARTS = 1000 };

enum python_frames {
    SCALAR_FRAMES = 1,
    EMPTY_TABLE_FRAMES = 2,
    KEY_FRAMES = 2,
    QUOTED_KEY_FRAMES = 1,
    ARRAY_FRAMES = 3,
    ITEM_FRAMES = 2,
    PAIR_FRAMES = 3,
};

static bool refuse_long_key(struct toml_reader *reader)
{
    return failure_raise(reader->failure, "RecursionError", text_of("TOML key has more than the allowed 1000 parts"));
}

static bool is_bare_key_character(int character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '-' || character == '_';
}

static bool read_quoted_key(struct toml_reader *reader, bool literal, struct text *part)
{
    reader->python_frames += QUOTED_KEY_FRAMES;
    bool read = toml_frames_fit(reader, TOML_STRING_FRAMES);
    if (read && literal) {
        read = toml_read_literal_string(reader, part);
    } else if (read) {
        reader->offset++;
        read = toml_read_basic_string(reader, false, part);
    }
    reader->python_frames -= QUOTED_KEY_FRAMES;
    return read;
}

static bool read_key_part(struct toml_reader *reader, struct text *part)
{
    int character = toml_peek(reader, 0);
    if (is_bare_key_character(character)) {
        size_t start = reader->offset;
        while (is_bare_key_character(toml_peek(reader, 0))) {
            reader->offset++;
        }
        part->bytes = reader->source.bytes + start;
        part->length = reader->offset - start;
        return true;
    }
    if (character == '\'' || character == '"') {
        return read_quoted_key(reader, character == '\'', part);
    }
    return toml_error_literal(reader, reader->offset, "Invalid initial character for a key part");
}

static void add_part(struct arena *arena, struct toml_key *key, size_t *capacity, struct text part)
{
    if (key->count == *capacity) {
        struct text *parts = arena_allocate(arena, *capacity * 2 * sizeof *parts);
        for (size_t i = 0; i < key->count; i++) {
            parts[i] = key->parts[i];
        }
        key->parts = parts;
        *capacity *= 2;
    }
    key->parts[key->count++] = part;
}

bool toml_read_key(struct toml_reader *reader, struct toml_key *key)
{
    size_t capacity = KEY_FIRST_CAPACITY;
    struct text part;
    key->parts = arena_allocate(reader->arena, capacity * sizeof *key->parts);
    key->count = 0;
    for (;;) {
        if (!read_key_part(reader, &part)) {
            return false;
        }
        add_part(reader->arena, key, &capacity, part);
        if (key->count > MAX_KEY_PARTS) {
            return refuse_long_key(reader);
        }
        toml_skip_spaces(reader);
        if (toml_peek(reader, 0) != '.') {
            return true;
        }
        reader->offset++;
        toml_skip_spaces(reader);
    }
}

bool toml_read_key_value(struct toml_reader *reader, struct toml_key *key, struct json_value **value)
{
    if (!toml_read_key(reader, key)) {
        return false;
    }
    if (toml_peek(reader, 0) != '=') {
        return toml_error_literal(reader, reader->offset, "Expected '=' after a key in a key/value pair");
    }
    reader->offset++;
    toml_skip_spaces(reader);
    return toml_read_value(reader, value);
}

static bool array_closes(struct toml_reader *reader, bool *closed)
{
    *closed = toml_peek(reader, 0) == ']';
    reader->offset += *closed ? 1 : 0;
    return true;
}

static bool read_array_item(struct toml_reader *reader, struct json_value *array, bool *closed)
{
    struct json_value *item = NULL;
    if (!toml_read_value(reader, &item) || !toml_skip_array_space(reader)) {
        return false;
    }
    json_append(reader->arena, array, item);
    if (array_closes(reader, closed) && *closed) {
        return true;
    }
    if (toml_peek(reader, 0) != ',') {
        return toml_error_literal(reader, reader->offset, "Unclosed array");
    }
    reader->offset++;
    return toml_skip_array_space(reader) && array_closes(reader, closed);
}

static bool read_array_items(struct toml_reader *reader, struct json_value *array)
{
    bool closed = false;
    if (!toml_skip_array_space(reader) || !array_closes(reader, &closed)) {
        return false;
    }
    while (!closed) {
        if (!read_array_item(reader, array, &closed)) {
            return false;
        }
    }
    return true;
}

static bool read_array(struct toml_reader *reader, struct json_value **value)
{
    if (!toml_frames_fit(reader, ARRAY_FRAMES)) {
        return false;
    }
    *value = json_new(reader->arena, JSON_ARRAY);
    reader->offset++;
    reader->python_frames += ITEM_FRAMES;
    bool read = read_array_items(reader, *value);
    reader->python_frames -= ITEM_FRAMES;
    return read;
}

static bool refuse_duplicate_inline_key(struct toml_reader *reader, struct text stem)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "Duplicate inline table key ");
    pyrepr_text(&message, stem);
    return toml_error(reader, reader->offset, buffer_text(&message));
}

static bool refuse_frozen(struct toml_reader *reader, struct toml_key key)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "Cannot mutate immutable namespace ");
    toml_add_key_repr(&message, key);
    return toml_error(reader, reader->offset, buffer_text(&message));
}

struct inline_pair {
    struct toml_key key;
    struct json_value *value;
};

static bool read_inline_key_value(struct toml_reader *reader, struct inline_pair *pair)
{
    reader->python_frames += PAIR_FRAMES;
    bool read = toml_frames_fit(reader, KEY_FRAMES) && toml_read_key_value(reader, &pair->key, &pair->value);
    reader->python_frames -= PAIR_FRAMES;
    return read;
}

static bool store_inline_pair(struct toml_reader *reader, struct json_value *table, struct toml_flags *flags,
                              struct inline_pair *pair)
{
    if (!read_inline_key_value(reader, pair)) {
        return false;
    }
    struct toml_key key = pair->key;
    if (toml_flags_is(flags, key, TOML_FROZEN)) {
        return refuse_frozen(reader, key);
    }
    struct toml_key parent = {key.parts, key.count - 1};
    struct json_value *nest = toml_nest(reader->arena, table, parent, false);
    if (nest == NULL) {
        return toml_error_literal(reader, reader->offset, "Cannot overwrite a value");
    }
    if (json_get(nest, key.parts[key.count - 1]) != NULL) {
        return refuse_duplicate_inline_key(reader, key.parts[key.count - 1]);
    }
    json_put(reader->arena, nest, key.parts[key.count - 1], pair->value);
    return true;
}

static bool read_inline_member(struct toml_reader *reader, struct json_value *table, struct toml_flags *flags, bool *closed)
{
    struct inline_pair pair;
    if (!store_inline_pair(reader, table, flags, &pair)) {
        return false;
    }
    toml_skip_spaces(reader);
    int separator = toml_peek(reader, 0);
    if (separator != '}' && separator != ',') {
        return toml_error_literal(reader, reader->offset, "Unclosed inline table");
    }
    reader->offset++;
    *closed = separator == '}';
    if (*closed) {
        return true;
    }
    if (pair.value->kind == JSON_OBJECT || pair.value->kind == JSON_ARRAY) {
        toml_flags_set(flags, pair.key, TOML_FROZEN, true);
    }
    toml_skip_spaces(reader);
    return true;
}

static bool read_inline_table(struct toml_reader *reader, struct json_value **table)
{
    struct toml_flags flags;
    toml_flags_start(&flags, reader->arena);
    *table = json_new(reader->arena, JSON_OBJECT);
    reader->offset++;
    toml_skip_spaces(reader);
    bool closed = toml_peek(reader, 0) == '}';
    reader->offset += closed ? 1 : 0;
    if (!toml_frames_fit(reader, EMPTY_TABLE_FRAMES)) {
        return false;
    }
    while (!closed) {
        if (!read_inline_member(reader, *table, &flags, &closed)) {
            return false;
        }
    }
    return true;
}

static bool read_string_value(struct toml_reader *reader, struct json_value **value)
{
    if (!toml_frames_fit(reader, TOML_STRING_FRAMES)) {
        return false;
    }
    struct text string;
    bool literal = toml_peek(reader, 0) == '\'';
    bool done = false;
    if (toml_starts_with(reader, literal ? "'''" : "\"\"\"")) {
        done = toml_read_multiline_string(reader, literal, &string);
    } else if (literal) {
        done = toml_read_literal_string(reader, &string);
    } else {
        reader->offset++;
        done = toml_read_basic_string(reader, false, &string);
    }
    *value = done ? json_string(reader->arena, string) : NULL;
    return done;
}

static bool read_boolean(struct toml_reader *reader, struct json_value **value, bool *matched)
{
    bool truth = toml_starts_with(reader, "true");
    *matched = truth || toml_starts_with(reader, "false");
    if (*matched) {
        reader->offset += truth ? 4 : 5;
        *value = json_boolean(reader->arena, truth);
    }
    return true;
}

static bool read_scalar_value(struct toml_reader *reader, struct json_value **value)
{
    return toml_frames_fit(reader, SCALAR_FRAMES) && toml_read_scalar(reader, value);
}

bool toml_read_value(struct toml_reader *reader, struct json_value **value)
{
    int character = toml_peek(reader, 0);
    bool matched = false;
    if (character == '"' || character == '\'') {
        return read_string_value(reader, value);
    }
    if ((character == 't' || character == 'f') && read_boolean(reader, value, &matched) && matched) {
        return true;
    }
    if (character == '[') {
        return read_array(reader, value);
    }
    if (character == '{') {
        return read_inline_table(reader, value);
    }
    return read_scalar_value(reader, value);
}
