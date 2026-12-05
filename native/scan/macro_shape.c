#include "macro_shape.h"

#include "pytext.h"
#include "tokens.h"

struct token_span {
    const struct token *tokens;
    size_t count;
};

static bool is_function_like(struct text rest)
{
    return rest.length > 0 && rest.bytes[0] == '(';
}

static bool split_body(struct text rest, struct text *body)
{
    *body = rest;
    if (!is_function_like(rest)) {
        return true;
    }
    size_t closing = text_find(rest, text_of(")"), 0);
    *body = text_from(rest, closing < rest.length ? closing + 1 : closing);
    return closing < rest.length;
}

static bool has_statement(const struct names *names, struct token_span body)
{
    for (size_t i = 0; i < body.count; i++) {
        if (names_is(names, body.tokens[i].name, NAME_NOT_IN_A_MACRO | NAME_STATEMENT_WORD)) {
            return true;
        }
    }
    return false;
}

static bool is_balanced(struct names *names, struct token_span body)
{
    unsigned *open = arena_allocate(names->arena, (body.count + 1) * sizeof *open);
    size_t depth = 0;
    for (size_t i = 0; i < body.count; i++) {
        unsigned name = body.tokens[i].name;
        if (name == NAME_OPEN_PARENTHESIS || name == NAME_OPEN_BRACKET) {
            open[depth++] = name;
        } else if (name == NAME_CLOSE_PARENTHESIS || name == NAME_CLOSE_BRACKET) {
            unsigned wanted = name == NAME_CLOSE_PARENTHESIS ? NAME_OPEN_PARENTHESIS : NAME_OPEN_BRACKET;
            if (depth == 0 || open[--depth] != wanted) {
                return false;
            }
        }
    }
    return depth == 0;
}

static bool is_one_group(struct token_span body)
{
    long depth = 0;
    for (size_t i = 0; i < body.count; i++) {
        unsigned name = body.tokens[i].name;
        depth += (name == NAME_OPEN_PARENTHESIS) - (name == NAME_CLOSE_PARENTHESIS);
        if (depth == 0) {
            return i + 1 == body.count && body.tokens[0].name == NAME_OPEN_PARENTHESIS;
        }
    }
    return false;
}

static bool is_operand(const struct names *names, struct token_span body)
{
    if (body.count == 0) {
        return true;
    }
    size_t punctuators = 0;
    for (size_t i = 0; i < body.count; i++) {
        punctuators += body.tokens[i].kind == TOKEN_PUNCTUATOR ? 1 : 0;
    }
    struct token first = body.tokens[0];
    struct token last = body.tokens[body.count - 1];
    bool starts = first.kind != TOKEN_PUNCTUATOR || names_is(names, first.name, NAME_OPERAND_START);
    bool closes = last.name == NAME_CLOSE_PARENTHESIS || last.name == NAME_CLOSE_BRACKET;
    return punctuators < body.count && starts && (last.kind != TOKEN_PUNCTUATOR || closes);
}

bool macro_shape_is_allowed(struct names *names, struct text rest)
{
    struct text body;
    if (!split_body(rest, &body)) {
        return false;
    }
    struct list tokens = tokens_list(names, body);
    struct token_span span = {tokens.items, tokens.count};
    if (has_statement(names, span) || !is_balanced(names, span)) {
        return false;
    }
    return is_function_like(rest) ? is_one_group(span) : is_operand(names, span);
}

bool macro_parameters_close(struct text rest)
{
    struct text body;
    return split_body(rest, &body);
}

bool macro_can_make_a_name(struct names *names, struct text rest)
{
    struct text body;
    split_body(rest, &body);
    struct list tokens = tokens_list(names, body);
    const struct token *items = tokens.items;
    for (size_t i = 0; i < tokens.count; i++) {
        if (items[i].kind == TOKEN_IDENTIFIER) {
            return true;
        }
    }
    return tokens.count == 0;
}
