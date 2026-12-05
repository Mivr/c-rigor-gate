#include "pyparse_state.h"

static struct py_node *attribute(struct py_parser *parser, struct py_node *value)
{
    size_t mark = parser->position;
    const struct py_token *name = NULL;
    if (!py_take_op(parser, ".") || (name = py_take_name(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_ATTRIBUTE, value->first_line), value);
    node->has_text = true;
    node->text = name->name;
    return node;
}

static struct py_node *subscript(struct py_parser *parser, struct py_node *value)
{
    size_t mark = parser->position;
    struct py_node *slices = NULL;
    if (py_take_op(parser, "[")) {
        slices = py_weighted(parser, py_slices, 2);
    }
    if (slices == NULL || !py_take_op(parser, "]")) {
        return py_fail(parser, mark);
    }
    return py_add(parser, py_add(parser, py_new(parser, PY_SUBSCRIPT, value->first_line), value), slices);
}

static struct py_node *generator_call(struct py_parser *parser, struct py_node *value)
{
    struct py_node *generator = py_weighted(parser, py_genexp, 2);
    if (generator == NULL) {
        return NULL;
    }
    struct py_node *call = py_add(parser, py_add(parser, py_new(parser, PY_CALL, value->first_line), value), generator);
    call->split = 1;
    return call;
}

static struct py_node *call(struct py_parser *parser, struct py_node *value)
{
    size_t mark = parser->position;
    if (!py_take_op(parser, "(")) {
        return NULL;
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_CALL, value->first_line), value);
    if (py_enter(parser, 2)) {
        py_call_arguments(parser, node);
    }
    py_leave(parser, 2);
    return py_take_op(parser, ")") ? node : py_fail(parser, mark);
}

typedef struct py_node *trailer(struct py_parser *parser, struct py_node *value);

static struct py_node *primary_step(struct py_parser *parser, struct py_node *value)
{
    static trailer *const trailers[] = {attribute, generator_call, call, subscript};
    for (size_t i = 0; i < sizeof trailers / sizeof trailers[0]; i++) {
        struct py_node *node = trailers[i](parser, value);
        if (node != NULL || py_stopped(parser)) {
            return node;
        }
    }
    return NULL;
}

static struct py_node *primary_body(struct py_parser *parser)
{
    struct py_node *node = py_atom(parser);
    while (node != NULL) {
        struct py_node *next = primary_step(parser, node);
        if (next == NULL) {
            break;
        }
        node = next;
    }
    return node;
}

struct py_node *py_primary(struct py_parser *parser)
{
    if (!py_enter(parser, 4)) {
        return NULL;
    }
    struct py_node *node = py_memoized(parser, PY_MEMO_PRIMARY, primary_body);
    py_leave(parser, 4);
    return node;
}

static bool t_lookahead(const struct py_parser *parser)
{
    return py_check_op(parser, "(") || py_check_op(parser, "[") || py_check_op(parser, ".");
}

static struct py_node *t_primary_body(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *node = py_atom(parser);
    if (node == NULL || !t_lookahead(parser)) {
        return py_fail(parser, mark);
    }
    for (;;) {
        mark = parser->position;
        struct py_node *next = primary_step(parser, node);
        if (next == NULL || !t_lookahead(parser)) {
            parser->position = mark;
            return node;
        }
        node = next;
    }
}

static struct py_node *t_primary_memo(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_T_PRIMARY, t_primary_body);
}

struct py_node *py_t_primary(struct py_parser *parser)
{
    return py_weighted(parser, t_primary_memo, 4);
}

struct py_node *py_target_trailer(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *base = py_t_primary(parser);
    if (base == NULL) {
        return NULL;
    }
    struct py_node *node = attribute(parser, base);
    if (node == NULL && !py_stopped(parser)) {
        node = subscript(parser, base);
    }
    if (node == NULL || t_lookahead(parser)) {
        return py_fail(parser, mark);
    }
    return node;
}
