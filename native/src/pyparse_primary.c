#include "pyparse_state.h"

struct call_parts {
    struct py_list positional;
    struct py_list keywords;
};

static struct py_node *starred_expression(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *value = py_take_op(parser, "*") ? py_expression(parser) : NULL;
    return value == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_STARRED, line), value);
}

static struct py_node *slice_part(struct py_parser *parser, struct py_node *slice)
{
    struct py_node *part = py_expression(parser);
    if (part != NULL) {
        py_add(parser, slice, part);
    }
    return slice;
}

static struct py_node *slice(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *node = py_new(parser, PY_SLICE, py_line(parser));
    slice_part(parser, node);
    if (py_take_op(parser, ":")) {
        slice_part(parser, node);
        if (py_take_op(parser, ":")) {
            slice_part(parser, node);
        }
        return node;
    }
    parser->position = mark;
    return py_named_expression(parser);
}

static struct py_node *slice_or_starred(struct py_parser *parser)
{
    struct py_node *node = slice(parser);
    return node != NULL || py_stopped(parser) ? node : starred_expression(parser);
}

static struct py_node *slice_tuple(struct py_parser *parser, struct py_node *first)
{
    struct py_node *tuple = py_add(parser, py_new(parser, PY_TUPLE, first->first_line), first);
    for (;;) {
        size_t mark = parser->position;
        struct py_node *next = py_take_op(parser, ",") ? slice_or_starred(parser) : NULL;
        if (next == NULL) {
            parser->position = mark;
            break;
        }
        py_add(parser, tuple, next);
    }
    py_take_op(parser, ",");
    return tuple;
}

struct py_node *py_slices(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *first = slice(parser);
    if (first != NULL && !py_check_op(parser, ",")) {
        return first;
    }
    parser->position = mark;
    first = slice_or_starred(parser);
    return first == NULL ? NULL : slice_tuple(parser, first);
}

static struct py_node *positional(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *node = starred_expression(parser);
    if (node != NULL || py_stopped(parser)) {
        return node;
    }
    node = py_assignment_expression(parser);
    if (node == NULL && !py_stopped(parser)) {
        node = py_expression(parser);
        node = node != NULL && py_check_op(parser, ":=") ? NULL : node;
    }
    if (node == NULL || py_check_op(parser, "=")) {
        return py_fail(parser, mark);
    }
    return node;
}

static struct py_node *keyword_argument(struct py_parser *parser, bool double_star)
{
    size_t mark = parser->position;
    const struct py_token *name = py_take_name(parser);
    struct py_node *value = NULL;
    if (name != NULL && py_take_op(parser, "=") && (value = py_weighted(parser, py_expression, 2)) != NULL) {
        return py_add(parser, py_named(parser, PY_KEYWORD, name), value);
    }
    parser->position = mark;
    if (!double_star) {
        return starred_expression(parser);
    }
    size_t line = py_line(parser);
    value = py_take_op(parser, "**") ? py_expression(parser) : NULL;
    return value == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_KEYWORD, line), value);
}

static void sort_argument(struct py_parser *parser, struct call_parts *parts, struct py_node *node)
{
    py_list_add(parser, node->kind == PY_KEYWORD ? &parts->keywords : &parts->positional, node);
}

static size_t keyword_run(struct py_parser *parser, struct call_parts *parts, bool double_star)
{
    size_t taken = 0;
    for (;;) {
        size_t mark = parser->position;
        if (taken > 0 && !py_take_op(parser, ",")) {
            return taken;
        }
        struct py_node *node = keyword_argument(parser, double_star);
        if (node == NULL) {
            parser->position = mark;
            return taken;
        }
        sort_argument(parser, parts, node);
        taken++;
    }
}

static bool keyword_arguments(struct py_parser *parser, struct call_parts *parts)
{
    size_t mark = parser->position;
    struct call_parts saved = *parts;
    if (keyword_run(parser, parts, false) > 0) {
        size_t after = parser->position;
        struct call_parts single = *parts;
        if (py_take_op(parser, ",") && keyword_run(parser, parts, true) > 0) {
            return true;
        }
        parser->position = after;
        *parts = single;
        return true;
    }
    parser->position = mark;
    *parts = saved;
    return keyword_run(parser, parts, true) > 0;
}

static bool positional_arguments(struct py_parser *parser, struct call_parts *parts)
{
    struct py_node *node = positional(parser);
    if (node == NULL) {
        return false;
    }
    py_list_add(parser, &parts->positional, node);
    for (;;) {
        size_t mark = parser->position;
        node = py_take_op(parser, ",") ? positional(parser) : NULL;
        if (node == NULL) {
            parser->position = mark;
            return true;
        }
        py_list_add(parser, &parts->positional, node);
    }
}

static bool arguments(struct py_parser *parser, struct call_parts *parts)
{
    size_t mark = parser->position;
    if (positional_arguments(parser, parts)) {
        size_t after = parser->position;
        if (!(py_take_op(parser, ",") && keyword_arguments(parser, parts))) {
            parser->position = after;
        }
    } else if (py_stopped(parser) || !keyword_arguments(parser, parts)) {
        return false;
    }
    py_take_op(parser, ",");
    if (!py_check_op(parser, ")")) {
        parser->position = mark;
        return false;
    }
    return true;
}

struct py_node *py_call_arguments(struct py_parser *parser, struct py_node *call)
{
    struct call_parts parts = {{NULL, 0, 0}, {NULL, 0, 0}};
    if (!arguments(parser, &parts)) {
        return NULL;
    }
    py_add_list(parser, call, &parts.positional);
    call->split = parts.positional.count;
    return py_add_list(parser, call, &parts.keywords);
}
