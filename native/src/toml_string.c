#include "toml_string.h"

#include "buffer.h"
#include "pyrepr.h"

enum escape_frames { ESCAPE_FRAMES = TOML_STRING_FRAMES + 1, CHARACTER_FRAMES = 2, CONTINUATION_FRAMES = 1 };

static const char unescaped_backslash[] = "Unescaped '\\' in a string";

static int hex_digit(int character)
{
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if ((character | 0x20) >= 'a' && (character | 0x20) <= 'f') {
        return (character | 0x20) - 'a' + 10;
    }
    return -1;
}

static bool read_hex_character(struct toml_reader *reader, size_t digit_count, struct buffer *out)
{
    unsigned long code_point = 0;
    for (size_t i = 0; i < digit_count; i++) {
        int digit = hex_digit(toml_peek(reader, i));
        if (digit < 0) {
            return toml_error_literal(reader, reader->offset, "Invalid hex value");
        }
        code_point = code_point * 16 + (unsigned long)digit;
    }
    reader->offset += digit_count;
    if ((code_point >= 0xD800 && code_point <= 0xDFFF) || code_point > 0x10FFFF) {
        return toml_error_literal(reader, reader->offset, "Escaped character is not a Unicode scalar value");
    }
    buffer_add_code_point(out, code_point);
    return true;
}

static bool skip_line_continuation(struct toml_reader *reader, int letter)
{
    if (letter != '\n') {
        toml_skip_spaces(reader);
        if (toml_peek(reader, 0) == TOML_END) {
            return true;
        }
        if (toml_peek(reader, 0) != '\n') {
            return toml_error_literal(reader, reader->offset, unescaped_backslash);
        }
        reader->offset++;
    }
    while (toml_peek(reader, 0) == ' ' || toml_peek(reader, 0) == '\t' || toml_peek(reader, 0) == '\n') {
        reader->offset++;
    }
    return true;
}

static char simple_escape(int letter)
{
    static const char letters[] = "btnfr\"\\";
    static const char meanings[] = "\b\t\n\f\r\"\\";
    for (size_t i = 0; letters[i] != '\0'; i++) {
        if (letters[i] == letter) {
            return meanings[i];
        }
    }
    return '\0';
}

static bool is_continuation(int letter)
{
    return letter == ' ' || letter == '\t' || letter == '\n';
}

static bool read_simple_escape(struct toml_reader *reader, int letter, struct buffer *out)
{
    char meaning = simple_escape(letter);
    if (meaning == '\0') {
        return toml_error_literal(reader, reader->offset, unescaped_backslash);
    }
    buffer_add_byte(out, meaning);
    return true;
}

static bool read_escape(struct toml_reader *reader, bool multiline, struct buffer *out)
{
    int letter = toml_peek(reader, 1);
    size_t frames = ESCAPE_FRAMES + (multiline ? 1 : 0);
    reader->offset += 2;
    if (multiline && is_continuation(letter)) {
        return toml_frames_fit(reader, frames + CONTINUATION_FRAMES) && skip_line_continuation(reader, letter);
    }
    if (letter == 'u' || letter == 'U') {
        return toml_frames_fit(reader, frames + CHARACTER_FRAMES) && read_hex_character(reader, letter == 'u' ? 4 : 8, out);
    }
    return toml_frames_fit(reader, frames) && read_simple_escape(reader, letter, out);
}

static bool refuse_illegal(struct toml_reader *reader)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "Illegal character ");
    struct text character = {reader->source.bytes + reader->offset, 1};
    pyrepr_text(&message, character);
    return toml_error(reader, reader->offset, buffer_text(&message));
}

static bool is_closing_quote(const struct toml_reader *reader, bool multiline)
{
    return toml_peek(reader, 0) == '"' && (!multiline || toml_starts_with(reader, "\"\"\""));
}

static bool step_special(struct toml_reader *reader, bool multiline, struct buffer *out, int character)
{
    if (character == '\\') {
        return read_escape(reader, multiline, out);
    }
    if (character != '"' && toml_is_control(character, multiline)) {
        return refuse_illegal(reader);
    }
    reader->offset++;
    return true;
}

static bool read_basic_pieces(struct toml_reader *reader, bool multiline, struct buffer *out)
{
    size_t start = reader->offset;
    for (;;) {
        int character = toml_peek(reader, 0);
        if (character == TOML_END) {
            return toml_error_literal(reader, reader->offset, "Unterminated string");
        }
        bool closing = is_closing_quote(reader, multiline);
        if (closing || character == '\\') {
            buffer_add(out, reader->source.bytes + start, reader->offset - start);
        }
        if (closing) {
            reader->offset += multiline ? 3 : 1;
            return true;
        }
        if (!step_special(reader, multiline, out, character)) {
            return false;
        }
        start = character == '\\' ? reader->offset : start;
    }
}

bool toml_read_basic_string(struct toml_reader *reader, bool multiline, struct text *result)
{
    struct buffer out;
    buffer_start(&out, reader->arena);
    buffer_add(&out, "", 0);
    if (!read_basic_pieces(reader, multiline, &out)) {
        return false;
    }
    *result = buffer_text(&out);
    return true;
}

bool toml_read_literal_string(struct toml_reader *reader, struct text *result)
{
    size_t start = ++reader->offset;
    if (!toml_skip_until(reader, "'", false, true)) {
        return false;
    }
    result->bytes = reader->source.bytes + start;
    result->length = reader->offset - start;
    reader->offset++;
    return true;
}

static void add_closing_quotes(struct toml_reader *reader, char delimiter, struct buffer *out)
{
    for (int i = 0; i < 2 && toml_peek(reader, 0) == delimiter; i++) {
        buffer_add_byte(out, delimiter);
        reader->offset++;
    }
}

bool toml_read_multiline_string(struct toml_reader *reader, bool literal, struct text *result)
{
    reader->offset += 3;
    if (toml_peek(reader, 0) == '\n') {
        reader->offset++;
    }
    struct buffer out;
    buffer_start(&out, reader->arena);
    buffer_add(&out, "", 0);
    size_t start = reader->offset;
    if (literal && !toml_skip_until(reader, "\'\'\'", true, true)) {
        return false;
    }
    if (literal) {
        buffer_add(&out, reader->source.bytes + start, reader->offset - start);
        reader->offset += 3;
    } else if (!read_basic_pieces(reader, true, &out)) {
        return false;
    }
    add_closing_quotes(reader, literal ? '\'' : '"', &out);
    *result = buffer_text(&out);
    return true;
}
