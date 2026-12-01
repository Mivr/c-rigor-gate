#include "encode_error.h"

#include "buffer.h"
#include "utf8.h"

static size_t count_unencodable(struct codec codec, struct text contents, size_t start)
{
    size_t count = 0;
    while (start < contents.length) {
        size_t length = 1;
        if (utf8_decode(contents, start, &length) < codec.limit) {
            break;
        }
        start += length;
        count++;
    }
    return count;
}

static size_t first_unencodable(struct codec codec, struct text contents)
{
    size_t start = 0;
    while (start < contents.length && count_unencodable(codec, contents, start) == 0) {
        size_t length = 1;
        utf8_decode(contents, start, &length);
        start += length;
    }
    return start;
}

static void add_escape(struct buffer *message, unsigned long code_point)
{
    bool small = code_point <= 0xFF;
    bool large = code_point > 0xFFFF;
    buffer_add_string(message, small ? "\\x" : large ? "\\U" : "\\u");
    buffer_add_hex(message, code_point, small ? 2 : large ? 8 : 4);
}

static void add_position(struct buffer *message, size_t position, size_t count)
{
    buffer_add_string(message, count == 1 ? " in position " : "s in position ");
    buffer_add_unsigned(message, position);
    if (count > 1) {
        buffer_add_byte(message, '-');
        buffer_add_unsigned(message, position + count - 1);
    }
}

bool encode_error_refuse(struct arena *arena, struct codec codec, struct text contents, struct failure *failure)
{
    size_t start = first_unencodable(codec, contents);
    size_t count = count_unencodable(codec, contents, start);
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_byte(&message, '\'');
    buffer_add_string(&message, codec.name);
    buffer_add_string(&message, "' codec can't encode character");
    if (count == 1) {
        size_t length = 1;
        buffer_add_string(&message, " '");
        add_escape(&message, utf8_decode(contents, start, &length));
        buffer_add_byte(&message, '\'');
    }
    add_position(&message, utf8_count_code_points(contents, start), count);
    buffer_add_string(&message, ": ordinal not in range(");
    buffer_add_unsigned(&message, codec.limit);
    buffer_add_byte(&message, ')');
    return failure_raise(failure, "UnicodeEncodeError", buffer_text(&message));
}
