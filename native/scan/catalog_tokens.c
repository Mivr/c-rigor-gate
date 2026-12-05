#include "catalog.h"

#include <string.h>

struct lexing {
    struct work work;
    struct text bytes;
    size_t offset;
    size_t line;
    bool line_start;
    bool system;
    struct list tokens;
};

enum { LINE_NUMBER_LIMIT = 100000000, DECIMAL_BASE = 10, FIRST_VISIBLE = 33, LAST_VISIBLE = 126, SYSTEM_FLAG = 3 };

static bool is_letter(char symbol)
{
    return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || symbol == '_';
}

static bool is_digit(char symbol)
{
    return symbol >= '0' && symbol <= '9';
}

static bool is_blank(char symbol)
{
    return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\f' || symbol == '\v';
}

static char peek(const struct lexing *lexing, size_t ahead)
{
    size_t place = lexing->offset + ahead;
    return place < lexing->bytes.length ? lexing->bytes.bytes[place] : '\0';
}

static bool refuse(struct lexing *lexing, const char *problem)
{
    struct buffer message;
    buffer_start(&message, lexing->work.arena);
    buffer_add_string(&message, problem);
    buffer_add_string(&message, " at line ");
    buffer_add_unsigned(&message, lexing->line);
    return work_fail(lexing->work, "ScanError", &message);
}

static size_t line_end(const struct lexing *lexing)
{
    const char *start = lexing->bytes.bytes + lexing->offset;
    const char *found = memchr(start, '\n', lexing->bytes.length - lexing->offset);
    return found == NULL ? lexing->bytes.length : (size_t)(found - lexing->bytes.bytes);
}

static size_t skip_blanks(const struct lexing *lexing, size_t place, size_t end)
{
    while (place < end && is_blank(lexing->bytes.bytes[place])) {
        place++;
    }
    return place;
}

static size_t read_decimal(const struct lexing *lexing, size_t place, size_t end, size_t *number)
{
    *number = 0;
    while (place < end && is_digit(lexing->bytes.bytes[place]) && *number < LINE_NUMBER_LIMIT) {
        *number = *number * DECIMAL_BASE + (size_t)(lexing->bytes.bytes[place] - '0');
        place++;
    }
    return place;
}

static bool has_system_flag(const struct lexing *lexing, size_t place, size_t end)
{
    while (place < end && lexing->bytes.bytes[place] != '"') {
        place++;
    }
    place++;
    while (place < end && lexing->bytes.bytes[place] != '"') {
        place += lexing->bytes.bytes[place] == '\\' ? 2 : 1;
    }
    bool system = false;
    for (place = skip_blanks(lexing, place + 1, end); place < end; place = skip_blanks(lexing, place, end)) {
        size_t flag = 0;
        size_t after = read_decimal(lexing, place, end, &flag);
        system = system || flag == SYSTEM_FLAG;
        place = after > place ? after : place + 1;
    }
    return system;
}

static bool is_pragma(const struct lexing *lexing, size_t place, size_t end)
{
    struct text word = text_of("pragma");
    bool spelled = end - place >= word.length && memcmp(lexing->bytes.bytes + place, word.bytes, word.length) == 0;
    return spelled && (end - place == word.length || is_blank(lexing->bytes.bytes[place + word.length]));
}

static bool skip_directive(struct lexing *lexing)
{
    size_t end = line_end(lexing);
    size_t number = 0;
    size_t start = skip_blanks(lexing, lexing->offset + 1, end);
    size_t place = read_decimal(lexing, start, end, &number);
    if (place == start && !is_pragma(lexing, start, end)) {
        return refuse(lexing, "a directive that is not a line marker or a pragma");
    }
    if (number > 0) {
        lexing->line = number - 1;
        lexing->system = has_system_flag(lexing, place, end);
    }
    lexing->offset = end;
    return true;
}

static void count_lines(struct lexing *lexing, size_t start, size_t end)
{
    for (size_t place = start; place < end; place++) {
        lexing->line += lexing->bytes.bytes[place] == '\n' ? 1 : 0;
    }
}

static bool skip_comment(struct lexing *lexing)
{
    if (peek(lexing, 1) == '/') {
        lexing->offset = line_end(lexing);
        return true;
    }
    size_t start = lexing->offset + 2;
    for (size_t place = start; place + 1 < lexing->bytes.length; place++) {
        if (lexing->bytes.bytes[place] == '*' && lexing->bytes.bytes[place + 1] == '/') {
            count_lines(lexing, start, place);
            lexing->offset = place + 2;
            return true;
        }
    }
    return refuse(lexing, "a comment that does not end");
}

static size_t word_end(const struct lexing *lexing, bool number)
{
    size_t place = lexing->offset + 1;
    while (place < lexing->bytes.length) {
        char symbol = lexing->bytes.bytes[place];
        char before = lexing->bytes.bytes[place - 1];
        bool sign = number && (symbol == '+' || symbol == '-') && strchr("eEpP", before) != NULL;
        if (!is_letter(symbol) && !is_digit(symbol) && !sign && !(number && symbol == '.')) {
            break;
        }
        place++;
    }
    return place;
}

static size_t quoted_end(const struct lexing *lexing, char quote)
{
    size_t place = lexing->offset + 1;
    while (place < lexing->bytes.length && lexing->bytes.bytes[place] != quote && lexing->bytes.bytes[place] != '\n') {
        place += lexing->bytes.bytes[place] == '\\' ? 2 : 1;
    }
    return place < lexing->bytes.length && lexing->bytes.bytes[place] == quote ? place + 1 : 0;
}

static enum catalog_token_kind kind_of(const struct lexing *lexing, char symbol)
{
    if (is_letter(symbol)) {
        return CATALOG_NAME;
    }
    if (is_digit(symbol) || (symbol == '.' && is_digit(peek(lexing, 1)))) {
        return CATALOG_NUMBER;
    }
    return symbol == '"' ? CATALOG_STRING : symbol == '\'' ? CATALOG_CHARACTER : CATALOG_MARK;
}

static size_t token_end(const struct lexing *lexing, enum catalog_token_kind kind, char symbol)
{
    if (kind == CATALOG_NAME || kind == CATALOG_NUMBER) {
        return word_end(lexing, kind == CATALOG_NUMBER);
    }
    if (kind == CATALOG_STRING || kind == CATALOG_CHARACTER) {
        return quoted_end(lexing, symbol);
    }
    return symbol >= FIRST_VISIBLE && symbol <= LAST_VISIBLE ? lexing->offset + 1 : 0;
}

static bool is_digraph(const struct lexing *lexing, char symbol)
{
    char next = peek(lexing, 1);
    return (symbol == '<' && (next == ':' || next == '%')) || (symbol == ':' && next == '>') || (symbol == '%' && (next == '>' || next == ':'));
}

static bool add_token(struct lexing *lexing, char symbol)
{
    enum catalog_token_kind kind = kind_of(lexing, symbol);
    if (kind == CATALOG_MARK && is_digraph(lexing, symbol)) {
        return refuse(lexing, "a digraph");
    }
    size_t end = token_end(lexing, kind, symbol);
    if (end == 0) {
        return refuse(lexing, kind == CATALOG_MARK ? "a byte that is not visible ASCII" : "a literal that does not end");
    }
    struct catalog_token *token = list_add(lexing->work.arena, &lexing->tokens, sizeof *token);
    token->kind = kind;
    token->text = (struct text){lexing->bytes.bytes + lexing->offset, end - lexing->offset};
    token->line = lexing->line;
    token->system = lexing->system;
    lexing->offset = end;
    return true;
}

static bool lex_one(struct lexing *lexing)
{
    char symbol = peek(lexing, 0);
    if (symbol == '\n' || is_blank(symbol)) {
        lexing->line += symbol == '\n' ? 1 : 0;
        lexing->line_start = lexing->line_start || symbol == '\n';
        lexing->offset++;
        return true;
    }
    if (symbol == '#' && lexing->line_start) {
        return skip_directive(lexing);
    }
    lexing->line_start = false;
    if (symbol == '/' && (peek(lexing, 1) == '*' || peek(lexing, 1) == '/')) {
        return skip_comment(lexing);
    }
    return add_token(lexing, symbol);
}

bool catalog_tokenize(struct work work, struct text bytes, struct catalog_source *source)
{
    struct lexing lexing = {work, bytes, 0, 1, true, false, {NULL, 0, 0}};
    while (lexing.offset < bytes.length) {
        if (!lex_one(&lexing)) {
            return false;
        }
    }
    source->tokens = lexing.tokens.items;
    source->count = lexing.tokens.count;
    return true;
}

bool catalog_token_is(const struct catalog_source *source, size_t index, const char *spelling)
{
    return index < source->count && text_is(source->tokens[index].text, spelling);
}

bool catalog_token_kind_is(const struct catalog_source *source, size_t index, enum catalog_token_kind kind)
{
    return index < source->count && source->tokens[index].kind == kind;
}

size_t catalog_matching(const struct catalog_source *source, size_t open)
{
    size_t depth = 0;
    for (size_t index = open; index < source->count; index++) {
        const struct text spelling = source->tokens[index].text;
        bool opens = text_is(spelling, "{") || text_is(spelling, "(") || text_is(spelling, "[");
        bool closes = text_is(spelling, "}") || text_is(spelling, ")") || text_is(spelling, "]");
        depth = opens ? depth + 1 : closes ? depth - 1 : depth;
        if (closes && depth == 0) {
            return index;
        }
    }
    return source->count;
}
