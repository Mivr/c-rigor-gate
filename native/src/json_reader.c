#include "json_reader.h"

#include "buffer.h"

#include <string.h>

struct location {
    size_t line;
    size_t column;
    size_t position;
};

bool json_reader_at_end(const struct json_reader *reader)
{
    return reader->offset >= reader->input.length;
}

bool json_reader_looking_at(const struct json_reader *reader, char wanted)
{
    return !json_reader_at_end(reader) && reader->input.bytes[reader->offset] == wanted;
}

bool json_reader_has_word(const struct json_reader *reader, const char *word)
{
    if (!json_reader_looking_at(reader, word[0])) {
        return false;
    }
    size_t length = strlen(word);
    return reader->input.length - reader->offset >= length && memcmp(reader->input.bytes + reader->offset, word, length) == 0;
}

static bool is_space(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

void json_reader_skip_space(struct json_reader *reader)
{
    while (!json_reader_at_end(reader) && is_space(reader->input.bytes[reader->offset])) {
        reader->offset++;
    }
}

static struct location locate(struct text input, size_t byte_offset)
{
    struct location where = {1, 0, 0};
    size_t newline_position = 0;
    bool newline_seen = false;
    for (size_t offset = 0; offset < byte_offset && offset < input.length; offset++) {
        unsigned char byte = (unsigned char)input.bytes[offset];
        if ((byte & 0xC0) == 0x80) {
            continue;
        }
        if (byte == '\n') {
            where.line++;
            newline_position = where.position;
            newline_seen = true;
        }
        where.position++;
    }
    where.column = newline_seen ? where.position - newline_position : where.position + 1;
    return where;
}

bool json_reader_error(struct json_reader *reader, const char *message, size_t byte_offset)
{
    struct location where = locate(reader->input, byte_offset);
    struct buffer text;
    buffer_start(&text, reader->arena);
    buffer_add_string(&text, message);
    buffer_add_string(&text, ": line ");
    buffer_add_unsigned(&text, where.line);
    buffer_add_string(&text, " column ");
    buffer_add_unsigned(&text, where.column);
    buffer_add_string(&text, " (char ");
    buffer_add_unsigned(&text, where.position);
    buffer_add_byte(&text, ')');
    return failure_raise(reader->failure, "JSONDecodeError", buffer_text(&text));
}
