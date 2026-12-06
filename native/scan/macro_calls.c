#include "macro_calls.h"

#include "pytext.h"

#include <limits.h>

enum { BINARY = 2, OCTAL = 8, DECIMAL = 10, HEXADECIMAL = 16, NO_DIGIT = 99 };

static bool is_word_byte(char byte)
{
    bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
    return letter || (byte >= '0' && byte <= '9') || byte == '_';
}

size_t macro_word_end(struct text source, size_t start)
{
    size_t end = start;
    while (end < source.length && is_word_byte(source.bytes[end])) {
        end++;
    }
    return end;
}

static size_t comment_end(struct text source, size_t position)
{
    struct text rest = text_from(source, position);
    if (text_starts_with(rest, text_of("/*"))) {
        size_t close = text_find(source, text_of("*/"), position + 2);
        return close < source.length ? close + 2 : source.length;
    }
    if (text_starts_with(rest, text_of("//"))) {
        return text_find(source, text_of("\n"), position);
    }
    return position;
}

static bool is_gap_byte(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r' || byte == '\f' || byte == '\v' || byte == '\\';
}

static size_t gap_end(struct text source, size_t position)
{
    for (;;) {
        size_t next = comment_end(source, position);
        while (next < source.length && is_gap_byte(source.bytes[next])) {
            next++;
        }
        if (next == position) {
            return position;
        }
        position = next;
    }
}

static size_t quoted_end(struct text source, size_t position)
{
    char quote = source.bytes[position];
    for (size_t index = position + 1; index < source.length; index++) {
        if (source.bytes[index] == quote) {
            return index + 1;
        }
        index += source.bytes[index] == '\\' ? 1 : 0;
    }
    return source.length;
}

static size_t skipped_end(struct text source, size_t position)
{
    char byte = source.bytes[position];
    if (byte == '"' || byte == '\'') {
        return quoted_end(source, position);
    }
    size_t after = comment_end(source, position);
    return after > position ? after : position + 1;
}

static size_t arguments_end(struct text source, size_t open)
{
    long level = 0;
    size_t position = open;
    while (position < source.length) {
        level += (source.bytes[position] == '(') - (source.bytes[position] == ')');
        position = skipped_end(source, position);
        if (level == 0) {
            return position;
        }
    }
    return source.length;
}

struct text macro_call_text(struct text source, size_t start)
{
    size_t name_end = macro_word_end(source, start);
    if (name_end == start) {
        return text_slice(source, start, start);
    }
    size_t open = gap_end(source, name_end);
    bool called = open < source.length && source.bytes[open] == '(';
    return text_slice(source, start, called ? arguments_end(source, open) : name_end);
}

static char lower_byte(char byte)
{
    return byte >= 'A' && byte <= 'Z' ? (char)(byte - 'A' + 'a') : byte;
}

static unsigned digit_value(char byte)
{
    char lower = lower_byte(byte);
    if (byte >= '0' && byte <= '9') {
        return (unsigned)(byte - '0');
    }
    return lower >= 'a' && lower <= 'f' ? (unsigned)(lower - 'a') + DECIMAL : NO_DIGIT;
}

static bool is_suffix_byte(char byte)
{
    char lower = lower_byte(byte);
    return lower == 'u' || lower == 'l';
}

static struct text without_suffix(struct text word)
{
    while (word.length > 1 && is_suffix_byte(word.bytes[word.length - 1])) {
        word.length--;
    }
    return word;
}

static unsigned number_base(struct text digits)
{
    if (digits.length < 2 || digits.bytes[0] != '0') {
        return DECIMAL;
    }
    char mark = lower_byte(digits.bytes[1]);
    if (mark == 'x') {
        return HEXADECIMAL;
    }
    return mark == 'b' ? BINARY : OCTAL;
}

static bool number_value(struct text word, unsigned long long *value)
{
    struct text digits = without_suffix(word);
    unsigned base = number_base(digits);
    size_t position = base == HEXADECIMAL || base == BINARY ? 2 : 0;
    unsigned long long total = 0;
    if (position >= digits.length && position > 0) {
        return false;
    }
    for (; position < digits.length; position++) {
        unsigned digit = digit_value(digits.bytes[position]);
        if (digit >= base || total > (ULLONG_MAX - digit) / base) {
            return false;
        }
        total = total * base + digit;
    }
    *value = total;
    return true;
}

bool number_word_matches(struct text word, const struct node *literal)
{
    unsigned long long written = 0;
    unsigned long long made = 1;
    if (literal->kind != KIND_INTEGER_LITERAL) {
        return true;
    }
    return number_value(word, &written) && number_value(literal->value, &made) && written == made;
}
