#include "pystring.h"

#include "buffer.h"
#include "pyname.h"
#include "utf8.h"

#include <string.h>

struct escape_reader {
    struct text body;
    size_t offset;
    struct buffer *out;
};

static int hex_digit(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    if (digit >= 'a' && digit <= 'f') {
        return digit - 'a' + 10;
    }
    return digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
}

static char simple_escape(char letter)
{
    static const char letters[] = "\\'\"bftnrva";
    static const char values[] = "\\'\"\b\f\t\n\r\v\a";
    const char *found = letter == '\0' ? NULL : strchr(letters, letter);
    return found == NULL ? '\0' : values[found - letters];
}

static unsigned long octal_escape(struct escape_reader *reader, char first)
{
    unsigned long value = (unsigned long)(first - '0');
    for (int i = 0; i < 2 && reader->offset < reader->body.length; i++) {
        char digit = reader->body.bytes[reader->offset];
        if (digit < '0' || digit > '7') {
            break;
        }
        value = value * 8 + (unsigned long)(digit - '0');
        reader->offset++;
    }
    return value;
}

static enum py_decode hex_escape(struct escape_reader *reader, int count, unsigned long *value)
{
    *value = 0;
    for (int i = 0; i < count; i++) {
        if (reader->offset >= reader->body.length) {
            return PY_DECODE_SYNTAX;
        }
        int digit = hex_digit(reader->body.bytes[reader->offset++]);
        if (digit < 0) {
            return PY_DECODE_SYNTAX;
        }
        *value = *value * 16 + (unsigned long)digit;
    }
    return *value > 0x10FFFF ? PY_DECODE_SYNTAX : PY_DECODE_OK;
}

static enum py_decode name_escape(struct escape_reader *reader, unsigned long *value)
{
    if (reader->offset >= reader->body.length || reader->body.bytes[reader->offset] != '{') {
        return PY_DECODE_SYNTAX;
    }
    size_t start = ++reader->offset;
    while (reader->offset < reader->body.length && reader->body.bytes[reader->offset] != '}') {
        reader->offset++;
    }
    if (reader->offset >= reader->body.length || reader->offset == start) {
        return PY_DECODE_SYNTAX;
    }
    struct text name = {reader->body.bytes + start, reader->offset - start};
    reader->offset++;
    enum py_name_lookup found = py_name_lookup(name, value);
    return found == PY_NAME_FOUND ? PY_DECODE_OK : found == PY_NAME_UNKNOWN ? PY_DECODE_SYNTAX : PY_DECODE_UNDECIDED;
}

static enum py_decode coded_escape(struct escape_reader *reader, char letter)
{
    unsigned long value = 0;
    enum py_decode decoded = PY_DECODE_OK;
    if (letter >= '0' && letter <= '7') {
        value = octal_escape(reader, letter);
    } else if (letter == 'N') {
        decoded = name_escape(reader, &value);
    } else {
        decoded = hex_escape(reader, letter == 'x' ? 2 : letter == 'u' ? 4 : 8, &value);
    }
    if (decoded == PY_DECODE_OK) {
        buffer_add_code_point(reader->out, value);
    }
    return decoded;
}

static enum py_decode unicode_escape(struct escape_reader *reader)
{
    if (reader->offset + 1 >= reader->body.length || (unsigned char)reader->body.bytes[reader->offset + 1] >= 0x80) {
        buffer_add_byte(reader->out, '\\');
        reader->offset++;
        return PY_DECODE_OK;
    }
    char letter = reader->body.bytes[reader->offset + 1];
    reader->offset += 2;
    if (letter == '\n') {
        return PY_DECODE_OK;
    }
    if (simple_escape(letter) != '\0') {
        buffer_add_byte(reader->out, simple_escape(letter));
        return PY_DECODE_OK;
    }
    if ((letter >= '0' && letter <= '7') || strchr("xuUN", letter) != NULL) {
        return coded_escape(reader, letter);
    }
    buffer_add_byte(reader->out, '\\');
    buffer_add_byte(reader->out, letter);
    return PY_DECODE_OK;
}

static enum py_decode decode_unicode(struct arena *arena, struct text body, struct text *value)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    struct escape_reader reader = {body, 0, &out};
    while (reader.offset < body.length) {
        if (body.bytes[reader.offset] != '\\') {
            buffer_add_byte(&out, body.bytes[reader.offset++]);
            continue;
        }
        enum py_decode decoded = unicode_escape(&reader);
        if (decoded != PY_DECODE_OK) {
            return decoded;
        }
    }
    *value = buffer_text(&out);
    return PY_DECODE_OK;
}

static enum py_decode bytes_hex(struct escape_reader *reader)
{
    if (reader->offset + 1 >= reader->body.length) {
        return PY_DECODE_SYNTAX;
    }
    int high = hex_digit(reader->body.bytes[reader->offset]);
    int low = hex_digit(reader->body.bytes[reader->offset + 1]);
    if (high < 0 || low < 0) {
        return PY_DECODE_SYNTAX;
    }
    buffer_add_byte(reader->out, (char)(unsigned char)(high * 16 + low));
    reader->offset += 2;
    return PY_DECODE_OK;
}

static enum py_decode bytes_escape(struct escape_reader *reader)
{
    char letter = reader->body.bytes[reader->offset + 1];
    reader->offset += 2;
    if (letter == '\n') {
        return PY_DECODE_OK;
    }
    if (simple_escape(letter) != '\0') {
        buffer_add_byte(reader->out, simple_escape(letter));
    } else if (letter >= '0' && letter <= '7') {
        buffer_add_byte(reader->out, (char)(unsigned char)(octal_escape(reader, letter) & 0xFF));
    } else if (letter == 'x') {
        return bytes_hex(reader);
    } else {
        buffer_add_byte(reader->out, '\\');
        reader->offset--;
    }
    return PY_DECODE_OK;
}

static enum py_decode decode_bytes(struct arena *arena, struct text body, struct text *value)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    struct escape_reader reader = {body, 0, &out};
    while (reader.offset < body.length) {
        if (body.bytes[reader.offset] != '\\') {
            buffer_add_byte(&out, body.bytes[reader.offset++]);
            continue;
        }
        if (reader.offset + 1 >= body.length || bytes_escape(&reader) != PY_DECODE_OK) {
            return PY_DECODE_SYNTAX;
        }
    }
    *value = buffer_text(&out);
    return PY_DECODE_OK;
}

static bool has_backslash(struct text text)
{
    return text.length > 0 && memchr(text.bytes, '\\', text.length) != NULL;
}

static bool has_high_byte(struct text text)
{
    for (size_t i = 0; i < text.length; i++) {
        if ((unsigned char)text.bytes[i] >= 0x80) {
            return true;
        }
    }
    return false;
}

static struct text literal_body(struct text token, size_t *prefix_length, bool *raw, bool *bytes)
{
    size_t index = 0;
    while (token.bytes[index] != '\'' && token.bytes[index] != '"') {
        char letter = token.bytes[index++];
        *raw = *raw || letter == 'R' || letter == 'r';
        *bytes = *bytes || letter == 'B' || letter == 'b';
    }
    *prefix_length = index;
    char quote = token.bytes[index];
    struct text body = {token.bytes + index + 1, token.length - index - 2};
    if (body.length >= 4 && body.bytes[0] == quote && body.bytes[1] == quote) {
        body.bytes += 2;
        body.length -= 4;
    }
    return body;
}

enum py_decode py_string_literal(struct arena *arena, struct text token, struct py_literal *literal)
{
    size_t prefix_length = 0;
    bool raw = false;
    literal->bytes = false;
    struct text body = literal_body(token, &prefix_length, &raw, &literal->bytes);
    raw = raw || !has_backslash(body);
    literal->value = body;
    if (literal->bytes) {
        struct text rest = {token.bytes + prefix_length, token.length - prefix_length};
        if (has_high_byte(rest)) {
            return PY_DECODE_SYNTAX;
        }
        return raw ? PY_DECODE_OK : decode_bytes(arena, body, &literal->value);
    }
    return raw ? PY_DECODE_OK : decode_unicode(arena, body, &literal->value);
}

enum py_decode py_fstring_text(struct arena *arena, struct text text, bool raw, struct text *value)
{
    *value = text;
    if (raw || !has_backslash(text)) {
        return PY_DECODE_OK;
    }
    return decode_unicode(arena, text, value);
}
