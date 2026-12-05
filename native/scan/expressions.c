#include "expressions.h"

#include "pytext.h"

#include <limits.h>

static bool is_wrapper(const struct node *node)
{
    return node->kind == KIND_IMPLICIT_CAST || node->kind == KIND_PARENTHESES || node->kind == KIND_EXPLICIT_CAST;
}

struct node *peel_casts(struct node *expression)
{
    while (is_wrapper(expression) && node_only_child(expression) != NULL) {
        expression = node_only_child(expression);
    }
    return expression;
}

struct node *peel(struct node *expression)
{
    static const char *const operators[] = {"*", "&"};
    for (;;) {
        bool pointed = expression->kind == KIND_UNARY && node_operator_is(expression, operators, 2);
        struct node *inner = is_wrapper(expression) || pointed ? node_only_child(expression) : NULL;
        if (inner == NULL) {
            return expression;
        }
        expression = inner;
    }
}

const struct node *function_reference(const struct node *node)
{
    const struct node *referenced = node->kind == KIND_DECLARATION_REFERENCE ? node->referenced : NULL;
    return referenced != NULL && referenced->kind == KIND_FUNCTION ? referenced : NULL;
}

bool is_null_constant(const struct node *node)
{
    while (node != NULL) {
        bool zero = node->kind == KIND_INTEGER_LITERAL && node_is(node, NODE_TEXT_VALUE) && text_is(node->value, "0");
        if (zero || node->cast == CAST_NULL_TO_POINTER) {
            return true;
        }
        node = is_wrapper(node) ? node_only_child(node) : NULL;
    }
    return false;
}

bool is_pointer_typed(const struct node *node)
{
    return text_contains(node->type, "(*") || text_contains(node->desugared_type, "(*");
}

struct literal literal_number(struct text digits)
{
    struct literal literal = {false, false, false, 0};
    size_t start = 0;
    if (digits.length > 0 && (digits.bytes[0] == '-' || digits.bytes[0] == '+')) {
        literal.negative = digits.bytes[0] == '-';
        start = 1;
    }
    for (size_t i = start; i < digits.length; i++) {
        if (digits.bytes[i] < '0' || digits.bytes[i] > '9') {
            return literal;
        }
        unsigned digit = (unsigned)(digits.bytes[i] - '0');
        literal.huge = literal.huge || literal.magnitude > (ULLONG_MAX - digit) / 10;
        literal.magnitude = literal.magnitude * 10 + digit;
    }
    literal.known = digits.length > start;
    return literal;
}

struct literal literal_of(const struct node *node)
{
    static const char *const signs[] = {"-", "+"};
    bool negative = false;
    while (node != NULL && node->kind != KIND_INTEGER_LITERAL && node->kind != KIND_CHARACTER_LITERAL) {
        bool sign = node->kind == KIND_UNARY && node_operator_is(node, signs, 2);
        bool inner = sign || node->kind == KIND_PARENTHESES || node->kind == KIND_IMPLICIT_CAST;
        negative = negative != (sign && text_is(node->operator, "-"));
        node = inner ? node_only_child(node) : NULL;
    }
    struct literal literal = literal_number(node == NULL ? text_of("") : node->value);
    literal.negative = literal.negative != negative;
    return literal;
}

bool is_zero_or_one(const struct literal *literal)
{
    bool zero = literal->magnitude == 0;
    return literal->known && !literal->huge && (zero || (literal->magnitude == 1 && !literal->negative));
}
