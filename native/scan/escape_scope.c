#include "escape_scope.h"

#include "escape_kinds.h"

static bool opens_level(unsigned name)
{
    return name == NAME_OPEN_PARENTHESIS || name == NAME_OPEN_BRACKET || name == NAME_OPEN_BRACE;
}

static bool closes_level(unsigned name)
{
    return name == NAME_CLOSE_PARENTHESIS || name == NAME_CLOSE_BRACKET || name == NAME_CLOSE_BRACE;
}

bool next_top_chunk(struct name_span texts, size_t *start, struct name_span *chunk)
{
    long level = 0;
    if (*start > texts.count) {
        return false;
    }
    size_t end = *start;
    while (end < texts.count && (texts.names[end] != NAME_COMMA || level != 0)) {
        level += (opens_level(texts.names[end]) ? 1 : 0) - (closes_level(texts.names[end]) ? 1 : 0);
        end++;
    }
    *chunk = span_part(texts, *start, end);
    *start = end + 1;
    return true;
}

static enum escape_kind declared_kind(struct name_span words, size_t position, bool parameter)
{
    bool subscripted = span_has(span_part(words, position + 1, words.count), NAME_OPEN_BRACKET);
    if (span_has(words, NAME_STATIC) || span_has(words, NAME_EXTERN)) {
        return ESCAPE_STATIC;
    }
    bool starred = span_has(span_part(words, 0, position), NAME_STAR);
    if (span_has(words, NAME_OPEN_PARENTHESIS) || starred || (parameter && subscripted)) {
        return ESCAPE_POINTER;
    }
    return subscripted ? ESCAPE_ARRAY : ESCAPE_PLAIN;
}

static bool is_wrapped(struct name_span words, size_t position)
{
    unsigned before = words.names[position > 0 ? position - 1 : words.count - 1];
    return before == NAME_OPEN_PARENTHESIS || before == NAME_STAR;
}

static bool declared_position(const struct names *names, struct name_span words, size_t *position)
{
    bool wrapped = span_has(words, NAME_OPEN_PARENTHESIS);
    bool found = false;
    for (size_t i = 0; i < words.count; i++) {
        if (!names_is_declarable(names, words.names[i]) || (wrapped && (found || !is_wrapped(words, i)))) {
            continue;
        }
        *position = i;
        found = true;
    }
    return found;
}

static void set_kind(struct escape_scope *scope, unsigned name, enum escape_kind kind)
{
    if (!id_map_add(scope->names->arena, &scope->kinds, name, kind)) {
        *id_map_value(&scope->kinds, name) = kind;
    }
}

void escape_scope_declare(struct escape_scope *scope, struct name_span texts, bool parameter)
{
    struct name_span words = span_part(texts, 0, top_equals(texts));
    size_t position = 0;
    if (declared_position(scope->names, words, &position)) {
        set_kind(scope, words.names[position], declared_kind(words, position, parameter));
    }
}

void escape_scope_parameters(struct escape_scope *scope, struct name_span head)
{
    size_t opening = 0;
    if (head.count == 0 || head.names[head.count - 1] != NAME_CLOSE_PARENTHESIS ||
        !find_opening(head, head.count - 1, &opening)) {
        return;
    }
    struct name_span list = span_part(head, opening + 1, head.count - 1);
    struct name_span declarator;
    size_t start = 0;
    while (next_top_chunk(list, &start, &declarator)) {
        if (declarator.count != 1 || declarator.names[0] != NAME_VOID) {
            escape_scope_declare(scope, declarator, true);
        }
    }
}

static bool pairs_names(const struct names *names, struct name_span words)
{
    for (size_t i = 0; i + 1 < words.count; i++) {
        if (names_is_plain_identifier(names, words.names[i]) && names_is_plain_identifier(names, words.names[i + 1])) {
            return true;
        }
    }
    return false;
}

static bool declares_pointer(const struct names *names, struct name_span words)
{
    if (span_has(words, NAME_ARROW) || span_has(words, NAME_DOT)) {
        return false;
    }
    for (size_t i = 0; i + 2 < words.count; i++) {
        if (names_is_plain_identifier(names, words.names[i]) && words.names[i + 1] == NAME_STAR &&
            names_is(names, words.names[i + 2], NAME_IDENTIFIER)) {
            return true;
        }
    }
    return false;
}

static bool is_declaration(const struct names *names, struct name_span texts)
{
    struct name_span words = span_part(texts, 0, top_equals(texts));
    if (words.count == 0 || names_is(names, words.names[0], NAME_NOT_A_DECLARATION)) {
        return false;
    }
    return names_is(names, words.names[0], NAME_TYPE_WORD) || pairs_names(names, words) || declares_pointer(names, words);
}

static enum escape_kind kind_of(const struct escape_scope *scope, unsigned name)
{
    const unsigned *kind = id_map_value(&scope->kinds, name);
    return kind == NULL ? ESCAPE_UNKNOWN : (enum escape_kind)*kind;
}

static void read_declared_chunk(struct escape_scope *scope, struct name_span chunk)
{
    size_t equals = top_equals(chunk);
    unsigned last = NAME_NONE;
    escape_scope_declare(scope, chunk, false);
    for (size_t i = 0; i < equals && equals < chunk.count; i++) {
        last = kind_of(scope, chunk.names[i]) != ESCAPE_UNKNOWN ? chunk.names[i] : last;
    }
    if (kind_of(scope, last) == ESCAPE_POINTER &&
        escape_scope_derives(scope, span_part(chunk, equals + 1, chunk.count))) {
        set_kind(scope, last, ESCAPE_DERIVED_POINTER);
    }
}

static void read_declaration(struct escape_scope *scope, struct name_span texts)
{
    struct name_span chunk;
    size_t start = 0;
    while (next_top_chunk(texts, &start, &chunk)) {
        read_declared_chunk(scope, chunk);
    }
}

static bool leaves_frame(const struct escape_scope *scope, struct name_span left)
{
    enum escape_kind kind = kind_of(scope, left.names[0]);
    if (left.names[0] == NAME_STAR || left.names[0] == NAME_OPEN_PARENTHESIS || kind == ESCAPE_UNKNOWN || kind == ESCAPE_STATIC) {
        return true;
    }
    if (kind == ESCAPE_POINTER || kind == ESCAPE_DERIVED_POINTER) {
        return left.count > 1;
    }
    return span_has(left, NAME_ARROW);
}

static bool stores_address(struct escape_scope *scope, struct name_span texts)
{
    size_t equals = top_equals(texts);
    if (equals == texts.count || equals == 0) {
        return false;
    }
    struct name_span left = span_part(texts, 0, equals);
    enum escape_kind kind = left.count == 1 ? kind_of(scope, left.names[0]) : ESCAPE_UNKNOWN;
    bool pointer = kind == ESCAPE_POINTER || kind == ESCAPE_DERIVED_POINTER;
    bool derives = escape_scope_derives(scope, span_part(texts, equals + 1, texts.count));
    if (pointer) {
        set_kind(scope, left.names[0], derives ? ESCAPE_DERIVED_POINTER : ESCAPE_POINTER);
    }
    return derives && !pointer && leaves_frame(scope, left);
}

static void add_found(struct escape_scope *scope, struct list *found, const char *site, struct place place)
{
    fact_add(scope->names->arena, found, text_of(site), place);
}

static bool passes_address(const struct escape_scope *scope, struct name_span arguments)
{
    struct name_span argument;
    size_t start = 0;
    while (next_top_chunk(arguments, &start, &argument)) {
        if (escape_scope_derives(scope, argument)) {
            return true;
        }
    }
    return false;
}

static void read_calls(struct escape_scope *scope, struct placed_span statement, struct list *found)
{
    struct name_span texts = statement.names;
    for (size_t i = 0; i + 1 < texts.count; i++) {
        size_t closing = 0;
        bool calls = names_is_declarable(scope->names, texts.names[i]) && texts.names[i + 1] == NAME_OPEN_PARENTHESIS;
        if (calls && find_closing(texts, i + 1, &closing) && passes_address(scope, span_part(texts, i + 2, closing))) {
            unsigned name = names_add_joined(scope->names, "call ", names_spelling(scope->names, texts.names[i]));
            fact_add(scope->names->arena, found, names_spelling(scope->names, name), statement.items[i].place);
        }
    }
}

void escape_scope_statement(struct escape_scope *scope, struct placed_span statement, struct list *found)
{
    struct name_span texts = statement.names;
    if (texts.count > 0 && texts.names[texts.count - 1] == NAME_SEMICOLON) {
        texts.count--;
    }
    if (texts.count == 0) {
        return;
    }
    if (texts.names[0] == NAME_RETURN) {
        if (escape_scope_derives(scope, span_part(texts, 1, texts.count))) {
            add_found(scope, found, "return", statement.items[0].place);
        }
    } else if (is_declaration(scope->names, texts)) {
        read_declaration(scope, texts);
    } else if (stores_address(scope, texts)) {
        add_found(scope, found, "store", statement.items[0].place);
    }
    statement.names = texts;
    read_calls(scope, statement, found);
}
