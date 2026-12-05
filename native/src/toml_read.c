#include "toml_read.h"

#include "buffer.h"
#include "document_limits.h"
#include "toml_flags.h"
#include "toml_nest.h"
#include "toml_value.h"
#include "utf8.h"

struct document {
    struct toml_reader *reader;
    struct json_value *root;
    struct toml_flags flags;
    struct toml_key header;
};

static bool refuse_key(struct toml_reader *reader, const char *before, struct toml_key key, const char *after)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, before);
    toml_add_key_repr(&message, key);
    buffer_add_string(&message, after);
    return toml_error(reader, reader->offset, buffer_text(&message));
}

static bool check_namespaces(struct document *document, struct toml_key key)
{
    for (size_t length = 1; length < key.count; length++) {
        struct toml_key prefix = toml_key_join(document->reader->arena, document->header, key, length);
        if (toml_flags_is(&document->flags, prefix, TOML_EXPLICIT_NEST)) {
            return refuse_key(document->reader, "Cannot redefine namespace ", prefix, "");
        }
        toml_flags_add_pending(&document->flags, prefix, TOML_EXPLICIT_NEST);
    }
    struct toml_key parent = toml_key_join(document->reader->arena, document->header, key, key.count - 1);
    if (toml_flags_is(&document->flags, parent, TOML_FROZEN)) {
        return refuse_key(document->reader, "Cannot mutate immutable namespace ", parent, "");
    }
    return true;
}

static bool key_value_rule(struct document *document)
{
    struct toml_reader *reader = document->reader;
    struct toml_key key;
    struct json_value *value = NULL;
    if (!toml_read_key_value(reader, &key, &value) || !check_namespaces(document, key)) {
        return false;
    }
    struct toml_key parent = toml_key_join(reader->arena, document->header, key, key.count - 1);
    struct json_value *nest = toml_nest(reader->arena, document->root, parent, true);
    if (nest == NULL || json_get(nest, key.parts[key.count - 1]) != NULL) {
        return toml_error_literal(reader, reader->offset, "Cannot overwrite a value");
    }
    if (value->kind == JSON_OBJECT || value->kind == JSON_ARRAY) {
        toml_flags_set(&document->flags, toml_key_join(reader->arena, document->header, key, key.count), TOML_FROZEN, true);
    }
    json_put(reader->arena, nest, key.parts[key.count - 1], value);
    return true;
}

static bool read_header_key(struct toml_reader *reader, size_t bracket_count, struct toml_key *key)
{
    reader->offset += bracket_count;
    toml_skip_spaces(reader);
    return toml_read_key(reader, key);
}

static bool table_rule(struct document *document)
{
    struct toml_reader *reader = document->reader;
    struct toml_key key;
    if (!read_header_key(reader, 1, &key)) {
        return false;
    }
    bool declared = toml_flags_is(&document->flags, key, TOML_EXPLICIT_NEST);
    if (declared || toml_flags_is(&document->flags, key, TOML_FROZEN)) {
        return refuse_key(reader, "Cannot declare ", key, " twice");
    }
    toml_flags_set(&document->flags, key, TOML_EXPLICIT_NEST, false);
    if (toml_nest(reader->arena, document->root, key, true) == NULL) {
        return toml_error_literal(reader, reader->offset, "Cannot overwrite a value");
    }
    if (toml_peek(reader, 0) != ']') {
        return toml_error_literal(reader, reader->offset, "Expected ']' at the end of a table declaration");
    }
    reader->offset++;
    document->header = key;
    return true;
}

static bool array_table_rule(struct document *document)
{
    struct toml_reader *reader = document->reader;
    struct toml_key key;
    if (!read_header_key(reader, 2, &key)) {
        return false;
    }
    if (toml_flags_is(&document->flags, key, TOML_FROZEN)) {
        return refuse_key(reader, "Cannot mutate immutable namespace ", key, "");
    }
    toml_flags_unset_all(&document->flags, key);
    toml_flags_set(&document->flags, key, TOML_EXPLICIT_NEST, false);
    if (!toml_append_nest(reader->arena, document->root, key)) {
        return toml_error_literal(reader, reader->offset, "Cannot overwrite a value");
    }
    if (!toml_starts_with(reader, "]]")) {
        return toml_error_literal(reader, reader->offset, "Expected ']]' at the end of an array declaration");
    }
    reader->offset += 2;
    document->header = key;
    return true;
}

static bool is_key_start(int character)
{
    bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    bool digit = character >= '0' && character <= '9';
    return letter || digit || character == '-' || character == '_' || character == '"' || character == '\'';
}

static bool statement(struct document *document)
{
    struct toml_reader *reader = document->reader;
    int character = toml_peek(reader, 0);
    bool done = true;
    if (is_key_start(character)) {
        done = key_value_rule(document);
    } else if (character == '[') {
        toml_flags_finalize_pending(&document->flags);
        done = toml_peek(reader, 1) == '[' ? array_table_rule(document) : table_rule(document);
    } else if (character != '#') {
        return toml_error_literal(reader, reader->offset, "Invalid statement");
    }
    toml_skip_spaces(reader);
    return done;
}

static bool statements(struct document *document)
{
    struct toml_reader *reader = document->reader;
    for (;;) {
        toml_skip_spaces(reader);
        int character = toml_peek(reader, 0);
        if (character == TOML_END) {
            return true;
        }
        if (character != '\n' && (!statement(document) || !toml_skip_comment(reader))) {
            return false;
        }
        character = toml_peek(reader, 0);
        if (character != TOML_END && character != '\n') {
            return toml_error_literal(reader, reader->offset, "Expected newline or end of document after a statement");
        }
        reader->offset += character == TOML_END ? 0 : 1;
    }
}

static bool nests_within(const struct json_value *value, size_t room)
{
    bool container = value->kind == JSON_OBJECT || value->kind == JSON_ARRAY;
    if (container && room == 0) {
        return false;
    }
    for (size_t i = 0; container && i < value->count; i++) {
        if (!nests_within(value->kind == JSON_OBJECT ? value->members[i].value : value->items[i], room - 1)) {
            return false;
        }
    }
    return true;
}

static struct text without_carriage_returns(struct arena *arena, struct text input)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < input.length; i++) {
        bool dropped = input.bytes[i] == '\r' && i + 1 < input.length && input.bytes[i + 1] == '\n';
        buffer_add(&out, input.bytes + i, dropped ? 0 : 1);
    }
    return buffer_text(&out);
}

bool toml_parse(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    if (!utf8_require_valid(arena, input, failure)) {
        return false;
    }
    struct toml_reader reader = {arena, without_carriage_returns(arena, input), 0, failure, 1};
    struct document document = {&reader, json_new(arena, JSON_OBJECT), {arena, NULL, NULL}, {NULL, 0}};
    toml_flags_start(&document.flags, arena);
    if (!statements(&document)) {
        return false;
    }
    if (!nests_within(document.root, TOML_DEPTH_LIMIT)) {
        return toml_refuse_depth(failure);
    }
    *result = document.root;
    return true;
}
