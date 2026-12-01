#include "tokens.h"

#include "pytext.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

struct digraph {
    const char *spelling;
    const char *meaning;
};

static const struct digraph digraphs[] = {{"%:%:", "##"}, {"<%", "{"}, {"%>", "}"}, {"<:", "["}, {":>", "]"}, {"%:", "#"}};

static bool is_digit(char letter)
{
    return letter >= '0' && letter <= '9';
}

static bool is_word(char letter)
{
    char lower = (char)(letter | 0x20);
    return (lower >= 'a' && lower <= 'z') || letter == '_' || is_digit(letter);
}

static char byte_at(struct text value, size_t offset)
{
    return offset < value.length ? value.bytes[offset] : '\0';
}

size_t word_bytes(struct text value, size_t start)
{
    size_t end = start;
    while (end < value.length && is_word(value.bytes[end])) {
        end++;
    }
    return end - start;
}

size_t identifier_length(struct text value, size_t start)
{
    return is_digit(byte_at(value, start)) ? 0 : word_bytes(value, start);
}

static size_t character_length(struct text value, size_t offset)
{
    size_t length = 0;
    utf8_decode(value, offset, &length);
    return length;
}

static bool find_quote(struct text line, char quote, size_t *offset)
{
    while (*offset < line.length && line.bytes[*offset] != quote && line.bytes[*offset] != '\n') {
        bool escape = line.bytes[*offset] == '\\';
        if (escape && *offset + 1 == line.length) {
            return false;
        }
        *offset += escape ? 1 + character_length(line, *offset + 1) : 1;
    }
    return byte_at(line, *offset) == quote && *offset < line.length;
}

static size_t literal_length(struct token_reader *reader, size_t quote_offset)
{
    char quote = byte_at(reader->line, quote_offset);
    if (quote != '"' && quote != '\'') {
        return 0;
    }
    size_t *unclosed = quote == '"' ? &reader->unclosed_string : &reader->unclosed_character;
    size_t end = quote_offset + 1;
    if (end <= *unclosed) {
        return 0;
    }
    if (!find_quote(reader->line, quote, &end)) {
        *unclosed = end;
        return 0;
    }
    return end + 1 - reader->offset;
}

static size_t literal_prefix(struct text line, size_t offset)
{
    char first = byte_at(line, offset);
    if (first == 'u' && byte_at(line, offset + 1) == '8') {
        return 2;
    }
    return first == 'u' || first == 'U' || first == 'L' ? 1 : 0;
}

static size_t number_length(struct text line, size_t start)
{
    size_t end = start + (byte_at(line, start) == '.' ? 1 : 0);
    if (!is_digit(byte_at(line, end))) {
        return 0;
    }
    end++;
    for (;;) {
        char letter = byte_at(line, end);
        char lower = (char)(letter | 0x20);
        char following = byte_at(line, end + 1);
        if ((lower == 'e' || lower == 'p') && (following == '+' || following == '-')) {
            end += 2;
        } else if (is_word(letter) || letter == '.') {
            end++;
        } else {
            return end - start;
        }
    }
}

static void read_punctuator(struct token_reader *reader, struct token *token)
{
    struct text rest = text_from(reader->line, reader->offset);
    token->kind = TOKEN_PUNCTUATOR;
    for (size_t i = 0; i < sizeof digraphs / sizeof digraphs[0]; i++) {
        struct text spelling = text_of(digraphs[i].spelling);
        if (text_starts_with(rest, spelling)) {
            token->name = names_add(reader->names, text_of(digraphs[i].meaning));
            reader->offset += spelling.length;
            return;
        }
    }
    size_t length = character_length(reader->line, reader->offset);
    token->name = names_add(reader->names, text_slice(rest, 0, length));
    reader->offset += length;
}

static size_t word_length(struct token_reader *reader, struct token *token)
{
    size_t length = literal_length(reader, reader->offset + literal_prefix(reader->line, reader->offset));
    if (length > 0) {
        char quote = reader->line.bytes[reader->offset + length - 1];
        token->kind = quote == '"' ? TOKEN_STRING : TOKEN_CHARACTER;
        return length;
    }
    length = identifier_length(reader->line, reader->offset);
    if (length > 0) {
        token->kind = TOKEN_IDENTIFIER;
        return length;
    }
    token->kind = TOKEN_NUMBER;
    return number_length(reader->line, reader->offset);
}

static void skip_space(struct token_reader *reader)
{
    while (reader->offset < reader->line.length) {
        size_t length = 0;
        if (!unicode_is_space(utf8_decode(reader->line, reader->offset, &length))) {
            return;
        }
        reader->offset += length;
    }
}

void tokens_open(struct token_reader *reader, struct names *names, struct text line)
{
    memset(reader, 0, sizeof *reader);
    reader->names = names;
    reader->line = line;
}

bool tokens_next(struct token_reader *reader, struct token *token)
{
    skip_space(reader);
    if (reader->offset >= reader->line.length) {
        return false;
    }
    size_t length = word_length(reader, token);
    if (length == 0) {
        read_punctuator(reader, token);
        return true;
    }
    token->name = names_add(reader->names, text_slice(reader->line, reader->offset, reader->offset + length));
    reader->offset += length;
    return true;
}

struct list tokens_list(struct names *names, struct text line)
{
    struct list found = {NULL, 0, 0};
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, names, line);
    while (tokens_next(&reader, &token)) {
        struct token *item = list_add(names->arena, &found, sizeof *item);
        *item = token;
    }
    return found;
}
