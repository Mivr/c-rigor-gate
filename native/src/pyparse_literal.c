#include "pyparse_state.h"

static struct py_node *number_constant(struct py_parser *parser, int wanted)
{
    const struct py_token *token = py_peek(parser);
    if (!py_take_kind(parser, PY_TOKEN_NUMBER)) {
        return NULL;
    }
    if (wanted == 1 && token->number == PY_NUMBER_COMPLEX) {
        parser->failed = true;
    }
    if (wanted == 2 && token->number != PY_NUMBER_COMPLEX) {
        parser->failed = true;
    }
    static const enum py_constant kinds[] = {PY_CONSTANT_INT, PY_CONSTANT_FLOAT, PY_CONSTANT_COMPLEX};
    struct py_node *node = py_new(parser, PY_CONSTANT, token->line);
    node->detail = (int)kinds[token->number];
    return node;
}

static struct py_node *signed_number(struct py_parser *parser, int wanted)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    bool negative = py_take_op(parser, "-");
    struct py_node *number = number_constant(parser, wanted);
    if (number == NULL) {
        return py_fail(parser, mark);
    }
    if (!negative) {
        return number;
    }
    struct py_node *node = py_new(parser, PY_UNARY_OP, line);
    node->detail = 1;
    return py_add(parser, node, number);
}

static struct py_node *complex_number(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *real = signed_number(parser, 1);
    bool plus = false;
    if (real == NULL || !((plus = py_take_op(parser, "+")) || py_take_op(parser, "-"))) {
        return py_fail(parser, mark);
    }
    struct py_node *imaginary = number_constant(parser, 2);
    if (imaginary == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_new(parser, PY_BIN_OP, real->line);
    node->detail = plus ? PY_ADD : PY_SUB;
    return py_add(parser, py_add(parser, node, real), imaginary);
}

static bool at_string(struct py_parser *parser)
{
    if (py_stopped(parser)) {
        return false;
    }
    enum py_token_kind kind = py_peek(parser)->kind;
    return kind == PY_TOKEN_STRING || kind == PY_TOKEN_FSTRING_START;
}

static bool at_singleton(struct py_parser *parser)
{
    return py_check_keyword(parser, "None") || py_check_keyword(parser, "True") || py_check_keyword(parser, "False");
}

struct py_node *py_pattern_literal(struct py_parser *parser, bool *singleton)
{
    size_t mark = parser->position;
    *singleton = false;
    struct py_node *node = signed_number(parser, 0);
    if (node != NULL && !py_check_op(parser, "+") && !py_check_op(parser, "-")) {
        return node;
    }
    parser->position = mark;
    node = py_stopped(parser) ? NULL : complex_number(parser);
    if (node == NULL && at_string(parser)) {
        node = py_strings(parser);
    }
    if (node != NULL || py_stopped(parser)) {
        return node;
    }
    *singleton = at_singleton(parser);
    return *singleton ? py_atom(parser) : NULL;
}
