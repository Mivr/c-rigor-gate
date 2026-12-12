#include "toml_reader.h"

#include "buffer.h"
#include "document_limits.h"
#include "pyrepr.h"
#include "utf8.h"

#include <string.h>

static void add_coordinates(struct buffer *out, struct text source, size_t offset)
{
    if (offset >= source.length) {
        buffer_add_string(out, " (at end of document)");
        return;
    }
    size_t line = 1;
    size_t last_newline = 0;
    for (size_t i = 0; i < offset; i++) {
        if (source.bytes[i] == '\n') {
            line++;
            last_newline = i;
        }
    }
    size_t position = utf8_count_code_points(source, offset);
    size_t column = line == 1 ? position + 1 : position - utf8_count_code_points(source, last_newline);
    buffer_add_string(out, " (at line ");
    buffer_add_unsigned(out, line);
    buffer_add_string(out, ", column ");
    buffer_add_unsigned(out, column);
    buffer_add_byte(out, ')');
}

bool toml_error(struct toml_reader *reader, size_t offset, struct text message)
{
    struct buffer out;
    buffer_start(&out, reader->arena);
    buffer_add_text(&out, message);
    add_coordinates(&out, reader->source, offset);
    return failure_raise(reader->failure, "TOMLDecodeError", buffer_text(&out));
}

bool toml_error_literal(struct toml_reader *reader, size_t offset, const char *message)
{
    return toml_error(reader, offset, text_of(message));
}

bool toml_unsupported(struct toml_reader *reader, const char *what)
{
    struct buffer out;
    buffer_start(&out, reader->arena);
    buffer_add_string(&out, what);
    buffer_add_string(&out, " are not supported");
    add_coordinates(&out, reader->source, reader->offset);
    return failure_raise(reader->failure, "NotImplementedError", buffer_text(&out));
}

bool toml_refuse_depth(struct failure *failure)
{
    return failure_raise(failure, "TOMLDecodeError", text_of("Nesting deeper than 256 levels"));
}

bool toml_nest_deeper(struct toml_reader *reader)
{
    if (reader->depth >= TOML_DEPTH_LIMIT) {
        return toml_refuse_depth(reader->failure);
    }
    reader->depth++;
    return true;
}

int toml_peek(const struct toml_reader *reader, size_t ahead)
{
    size_t offset = reader->offset + ahead;
    return offset < reader->source.length ? (unsigned char)reader->source.bytes[offset] : TOML_END;
}

bool toml_starts_with(const struct toml_reader *reader, const char *literal)
{
    size_t length = strlen(literal);
    return reader->source.length - reader->offset >= length &&
           memcmp(reader->source.bytes + reader->offset, literal, length) == 0;
}

void toml_skip_spaces(struct toml_reader *reader)
{
    while (toml_peek(reader, 0) == ' ' || toml_peek(reader, 0) == '\t') {
        reader->offset++;
    }
}

bool toml_is_control(int character, bool newline_allowed)
{
    if (character == '\t' || (newline_allowed && character == '\n')) {
        return false;
    }
    return (character >= 0 && character < 0x20) || character == 0x7F;
}

static size_t find(struct text source, size_t start, const char *expected)
{
    size_t length = strlen(expected);
    for (size_t offset = start; offset + length <= source.length; offset++) {
        if (memcmp(source.bytes + offset, expected, length) == 0) {
            return offset;
        }
    }
    return source.length;
}

static bool refuse_character(struct toml_reader *reader, size_t offset, const char *prefix)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, prefix);
    struct text character = {reader->source.bytes + offset, 1};
    pyrepr_text(&message, character);
    return toml_error(reader, offset, buffer_text(&message));
}

bool toml_skip_until(struct toml_reader *reader, const char *expected, bool newline_allowed, bool error_at_end)
{
    size_t found = find(reader->source, reader->offset, expected);
    if (found == reader->source.length && error_at_end) {
        struct buffer message;
        buffer_start(&message, reader->arena);
        buffer_add_string(&message, "Expected ");
        pyrepr_text(&message, text_of(expected));
        return toml_error(reader, found, buffer_text(&message));
    }
    for (size_t offset = reader->offset; offset < found; offset++) {
        if (toml_is_control((unsigned char)reader->source.bytes[offset], newline_allowed)) {
            return refuse_character(reader, offset, "Found invalid character ");
        }
    }
    reader->offset = found;
    return true;
}

bool toml_skip_comment(struct toml_reader *reader)
{
    if (toml_peek(reader, 0) != '#') {
        return true;
    }
    reader->offset++;
    return toml_skip_until(reader, "\n", false, false);
}

bool toml_skip_array_space(struct toml_reader *reader)
{
    for (;;) {
        size_t before = reader->offset;
        while (toml_peek(reader, 0) == ' ' || toml_peek(reader, 0) == '\t' || toml_peek(reader, 0) == '\n') {
            reader->offset++;
        }
        bool comment = toml_peek(reader, 0) == '#';
        if (comment && !toml_skip_comment(reader)) {
            return false;
        }
        if (reader->offset == before) {
            return true;
        }
    }
}

void toml_add_key_repr(struct buffer *out, struct toml_key key)
{
    buffer_add_byte(out, '(');
    for (size_t i = 0; i < key.count; i++) {
        buffer_add_string(out, i > 0 ? ", " : "");
        pyrepr_text(out, key.parts[i]);
    }
    buffer_add_string(out, key.count == 1 ? ",)" : ")");
}
