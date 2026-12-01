#include "json_read_string.h"

#include "buffer.h"

enum { HEX_DIGIT_COUNT = 4, SURROGATE_PAIR_LENGTH = 6 };

static const char invalid_unicode_escape[] = "Invalid \\uXXXX escape";

static bool at_end(const struct json_reader *reader)
{
    return reader->offset >= reader->input.length;
}

static char byte_at(const struct json_reader *reader, size_t offset)
{
    return reader->input.bytes[offset];
}

static bool read_hex(const struct json_reader *reader, size_t offset, unsigned long *code_point)
{
    *code_point = 0;
    for (size_t i = 0; i < HEX_DIGIT_COUNT; i++) {
        char digit = byte_at(reader, offset + i);
        unsigned long value = 0;
        if (digit >= '0' && digit <= '9') {
            value = (unsigned long)(digit - '0');
        } else if ((digit | 0x20) >= 'a' && (digit | 0x20) <= 'f') {
            value = (unsigned long)((digit | 0x20) - 'a' + 10);
        } else {
            return false;
        }
        *code_point = *code_point * 16 + value;
    }
    return true;
}

static bool join_low_surrogate(struct json_reader *reader, unsigned long *code_point)
{
    size_t offset = reader->offset;
    bool has_pair = offset + SURROGATE_PAIR_LENGTH < reader->input.length && byte_at(reader, offset) == '\\' &&
                    byte_at(reader, offset + 1) == 'u';
    if (*code_point < 0xD800 || *code_point > 0xDBFF || !has_pair) {
        return true;
    }
    unsigned long low = 0;
    if (!read_hex(reader, offset + 2, &low)) {
        return json_reader_error(reader, invalid_unicode_escape, offset + 1);
    }
    if (low >= 0xDC00 && low <= 0xDFFF) {
        *code_point = 0x10000 + ((*code_point - 0xD800) << 10) + (low - 0xDC00);
        reader->offset += SURROGATE_PAIR_LENGTH;
    }
    return true;
}

static bool read_unicode_escape(struct json_reader *reader, struct buffer *out)
{
    size_t letter = reader->offset;
    unsigned long code_point = 0;
    if (letter + 1 + HEX_DIGIT_COUNT >= reader->input.length || !read_hex(reader, letter + 1, &code_point)) {
        return json_reader_error(reader, invalid_unicode_escape, letter);
    }
    reader->offset = letter + 1 + HEX_DIGIT_COUNT;
    if (!join_low_surrogate(reader, &code_point)) {
        return false;
    }
    buffer_add_code_point(out, code_point);
    return true;
}

static char simple_escape(char letter)
{
    static const char letters[] = "\"\\/bfnrt";
    static const char meanings[] = "\"\\/\b\f\n\r\t";
    for (size_t i = 0; letters[i] != '\0'; i++) {
        if (letters[i] == letter) {
            return meanings[i];
        }
    }
    return '\0';
}

static bool read_escape(struct json_reader *reader, struct buffer *out, size_t begin)
{
    size_t backslash = reader->offset++;
    if (at_end(reader)) {
        return json_reader_error(reader, "Unterminated string starting at", begin);
    }
    char letter = byte_at(reader, reader->offset);
    if (letter == 'u') {
        return read_unicode_escape(reader, out);
    }
    char meaning = simple_escape(letter);
    if (meaning == '\0') {
        return json_reader_error(reader, "Invalid \\escape", backslash);
    }
    buffer_add_byte(out, meaning);
    reader->offset++;
    return true;
}

static void skip_plain(struct json_reader *reader)
{
    const unsigned char *bytes = (const unsigned char *)reader->input.bytes;
    size_t offset = reader->offset;
    while (offset < reader->input.length && bytes[offset] != '"' && bytes[offset] != '\\' && bytes[offset] >= 0x20) {
        offset++;
    }
    reader->offset = offset;
}

static void add_plain(struct json_reader *reader, struct buffer *out)
{
    size_t start = reader->offset;
    skip_plain(reader);
    if (reader->offset > start) {
        buffer_add(out, reader->input.bytes + start, reader->offset - start);
    }
}

static bool read_pieces(struct json_reader *reader, struct buffer *out, size_t begin)
{
    for (;;) {
        add_plain(reader, out);
        if (at_end(reader)) {
            return json_reader_error(reader, "Unterminated string starting at", begin);
        }
        char stop = byte_at(reader, reader->offset);
        if (stop == '"') {
            reader->offset++;
            return true;
        }
        if (stop != '\\') {
            return json_reader_error(reader, "Invalid control character at", reader->offset);
        }
        if (!read_escape(reader, out, begin)) {
            return false;
        }
    }
}

bool json_read_string(struct json_reader *reader, struct text *result)
{
    size_t begin = reader->offset++;
    size_t start = reader->offset;
    skip_plain(reader);
    if (json_reader_looking_at(reader, '"')) {
        result->bytes = reader->input.bytes + start;
        result->length = reader->offset - start;
        reader->offset++;
        return true;
    }
    reader->offset = start;
    struct buffer out;
    buffer_start(&out, reader->arena);
    if (!read_pieces(reader, &out, begin)) {
        return false;
    }
    *result = buffer_text(&out);
    return true;
}
