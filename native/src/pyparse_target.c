#include "pyparse_state.h"

static struct py_node *target_with_star_atom(struct py_parser *parser);

static struct py_node *sequence_node(struct py_parser *parser, enum py_kind kind, size_t line, const struct py_list *list)
{
    return py_add_list(parser, py_new(parser, kind, line), list);
}

static struct py_node *parenthesized_target(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    struct py_node *inner = target_with_star_atom(parser);
    if (inner != NULL && py_take_op(parser, ")")) {
        return inner;
    }
    parser->position = mark;
    struct py_list items = {NULL, 0, 0};
    if (py_gather(parser, &items, py_star_target)) {
        bool comma = py_take_op(parser, ",");
        if (items.count == 1 && !comma) {
            return py_fail(parser, mark);
        }
    }
    return py_take_op(parser, ")") ? sequence_node(parser, PY_TUPLE, line, &items) : py_fail(parser, mark);
}

static struct py_node *star_atom(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    const struct py_token *name = py_take_name(parser);
    if (name != NULL) {
        return py_name_node(parser, name);
    }
    if (py_take_op(parser, "(")) {
        struct py_node *node = parenthesized_target(parser, line);
        return node == NULL ? py_fail(parser, mark) : node;
    }
    if (!py_take_op(parser, "[")) {
        return NULL;
    }
    struct py_list items = {NULL, 0, 0};
    if (py_gather(parser, &items, py_star_target)) {
        py_take_op(parser, ",");
    }
    return py_take_op(parser, "]") ? sequence_node(parser, PY_LIST, line, &items) : py_fail(parser, mark);
}

static struct py_node *target_with_star_atom(struct py_parser *parser)
{
    struct py_node *node = py_target_trailer(parser);
    return node != NULL || py_stopped(parser) ? node : star_atom(parser);
}

static struct py_node *star_target_body(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_op(parser, "*")) {
        return target_with_star_atom(parser);
    }
    struct py_node *inner = py_check_op(parser, "*") ? NULL : py_star_target(parser);
    return inner == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_STARRED, line), inner);
}

struct py_node *py_star_target(struct py_parser *parser)
{
    if (!py_enter(parser, 1)) {
        return NULL;
    }
    struct py_node *node = py_memoized(parser, PY_MEMO_STAR_TARGET, star_target_body);
    py_leave(parser, 1);
    return node;
}

static struct py_node *star_targets(struct py_parser *parser);

struct py_node *py_star_targets(struct py_parser *parser)
{
    return py_weighted(parser, star_targets, 1);
}

static struct py_node *star_targets(struct py_parser *parser)
{
    struct py_list items = {NULL, 0, 0};
    if (!py_gather(parser, &items, py_star_target)) {
        return NULL;
    }
    bool comma = py_take_op(parser, ",");
    if (items.count == 1 && !comma) {
        return items.items[0];
    }
    return sequence_node(parser, PY_TUPLE, items.items[0]->line, &items);
}

struct py_node *py_single_subscript_attribute_target(struct py_parser *parser)
{
    return py_target_trailer(parser);
}

struct py_node *py_single_target(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *node = py_target_trailer(parser);
    const struct py_token *name = NULL;
    if (node != NULL || py_stopped(parser)) {
        return node;
    }
    if ((name = py_take_name(parser)) != NULL) {
        return py_name_node(parser, name);
    }
    if (!py_take_op(parser, "(")) {
        return NULL;
    }
    node = py_single_target(parser);
    return node != NULL && py_take_op(parser, ")") ? node : py_fail(parser, mark);
}

static struct py_node *del_target(struct py_parser *parser);

static struct py_node *del_sequence(struct py_parser *parser, bool parenthesis, size_t mark, size_t line)
{
    struct py_list items = {NULL, 0, 0};
    py_del_targets(parser, &items);
    if (!py_take_op(parser, parenthesis ? ")" : "]")) {
        return py_fail(parser, mark);
    }
    return sequence_node(parser, parenthesis ? PY_TUPLE : PY_LIST, line, &items);
}

static struct py_node *del_atom(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    const struct py_token *name = py_take_name(parser);
    if (name != NULL) {
        return py_name_node(parser, name);
    }
    if (py_take_op(parser, "(")) {
        struct py_node *inner = del_target(parser);
        if (inner != NULL && py_take_op(parser, ")")) {
            return inner;
        }
        parser->position = mark + 1;
        return del_sequence(parser, true, mark, line);
    }
    return py_take_op(parser, "[") ? del_sequence(parser, false, mark, line) : NULL;
}

static struct py_node *del_target_body(struct py_parser *parser)
{
    struct py_node *node = py_target_trailer(parser);
    return node != NULL || py_stopped(parser) ? node : del_atom(parser);
}

static struct py_node *del_target(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_DEL_TARGET, del_target_body);
}

bool py_del_targets(struct py_parser *parser, struct py_list *list)
{
    if (!py_gather(parser, list, del_target)) {
        return false;
    }
    py_take_op(parser, ",");
    return true;
}
