#include "pyparse_state.h"

struct py_node *py_assignment_expression(struct py_parser *parser)
{
    size_t mark = parser->position;
    const struct py_token *name = py_take_name(parser);
    struct py_node *value = NULL;
    if (name == NULL || !py_take_op(parser, ":=") || (value = py_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_NAMED_EXPR, name->line), py_name_node(parser, name));
    return py_add(parser, node, value);
}

struct py_node *py_unmemoized_named_expression(struct py_parser *parser)
{
    struct py_node *node = py_assignment_expression(parser);
    if (node != NULL || py_stopped(parser)) {
        return node;
    }
    node = py_expression(parser);
    return node != NULL && py_check_op(parser, ":=") ? NULL : node;
}

struct py_node *py_named_expression(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_NAMED_EXPRESSION, py_unmemoized_named_expression);
}

static struct py_node *starred(struct py_parser *parser, py_rule *otherwise)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_op(parser, "*")) {
        return otherwise(parser);
    }
    struct py_node *value = py_bitwise_or(parser);
    return value == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_STARRED, line), value);
}

static struct py_node *star_expression_body(struct py_parser *parser)
{
    return starred(parser, py_expression);
}

struct py_node *py_star_expression(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_STAR_EXPRESSION, star_expression_body);
}

struct py_node *py_star_named_expression(struct py_parser *parser)
{
    return starred(parser, py_named_expression);
}

bool py_gather(struct py_parser *parser, struct py_list *list, py_rule *element)
{
    struct py_node *node = element(parser);
    if (node == NULL) {
        return false;
    }
    py_list_add(parser, list, node);
    for (;;) {
        size_t mark = parser->position;
        node = py_take_op(parser, ",") ? element(parser) : NULL;
        if (node == NULL) {
            parser->position = mark;
            return true;
        }
        py_list_add(parser, list, node);
    }
}

bool py_star_named_expressions(struct py_parser *parser, struct py_list *list)
{
    if (!py_gather(parser, list, py_star_named_expression)) {
        return false;
    }
    py_take_op(parser, ",");
    return true;
}

struct py_node *py_star_expressions(struct py_parser *parser)
{
    struct py_node *first = py_star_expression(parser);
    if (first == NULL) {
        return NULL;
    }
    struct py_node *tuple = NULL;
    for (;;) {
        size_t mark = parser->position;
        struct py_node *next = py_take_op(parser, ",") ? py_star_expression(parser) : NULL;
        if (next == NULL) {
            parser->position = mark;
            break;
        }
        tuple = tuple != NULL ? tuple : py_add(parser, py_new(parser, PY_TUPLE, first->first_line), first);
        py_add(parser, tuple, next);
    }
    if (py_take_op(parser, ",") && tuple == NULL) {
        tuple = py_add(parser, py_new(parser, PY_TUPLE, first->first_line), first);
    }
    return tuple != NULL ? tuple : first;
}

struct py_node *py_yield_expression(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_keyword(parser, "yield")) {
        return NULL;
    }
    if (py_take_keyword(parser, "from")) {
        struct py_node *value = py_expression(parser);
        return value == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_YIELD_FROM, line), value);
    }
    struct py_node *node = py_new(parser, PY_YIELD, line);
    struct py_node *value = py_star_expressions(parser);
    return value == NULL ? node : py_add(parser, node, value);
}
