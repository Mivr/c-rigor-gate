#include "pyparse_state.h"

static struct py_node *block_body(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *holder = py_new(parser, PY_MODULE, py_line(parser));
    struct py_list body = {NULL, 0, 0};
    if (py_take_kind(parser, PY_TOKEN_NEWLINE)) {
        if (py_take_kind(parser, PY_TOKEN_INDENT) && py_statements(parser, &body) && py_take_kind(parser, PY_TOKEN_DEDENT)) {
            return py_add_list(parser, holder, &body);
        }
        parser->position = mark;
        body.count = 0;
    }
    return py_simple_statements(parser, &body) ? py_add_list(parser, holder, &body) : NULL;
}

bool py_block(struct py_parser *parser, struct py_list *list)
{
    if (!py_enter(parser, 4)) {
        return false;
    }
    struct py_node *holder = py_memoized(parser, PY_MEMO_BLOCK, block_body);
    py_leave(parser, 4);
    if (holder == NULL) {
        return false;
    }
    for (size_t i = 0; i < holder->count; i++) {
        py_list_add(parser, list, holder->items[i]);
    }
    return true;
}

static struct py_node *colon_block(struct py_parser *parser, struct py_node *node)
{
    struct py_list body = {NULL, 0, 0};
    if (!py_take_op(parser, ":") || !py_block(parser, &body)) {
        return NULL;
    }
    return py_add_list(parser, node, &body);
}

static struct py_node *else_block(struct py_parser *parser, struct py_node *node)
{
    size_t mark = parser->position;
    if (!py_take_keyword(parser, "else")) {
        return node;
    }
    return colon_block(parser, node) == NULL ? py_fail(parser, mark) : node;
}

static struct py_node *if_branch(struct py_parser *parser, const char *keyword);

static struct py_node *if_statement(struct py_parser *parser, const char *keyword)
{
    struct py_node *node = py_enter(parser, 1) ? if_branch(parser, keyword) : NULL;
    py_leave(parser, 1);
    return node;
}

static struct py_node *if_branch(struct py_parser *parser, const char *keyword)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *test = NULL;
    if (!py_take_keyword(parser, keyword) || (test = py_named_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = colon_block(parser, py_add(parser, py_new(parser, PY_IF, line), test));
    if (node == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *orelse = if_statement(parser, "elif");
    if (orelse != NULL) {
        return py_add(parser, node, orelse);
    }
    return py_stopped(parser) ? NULL : else_block(parser, node);
}

static struct py_node *while_statement(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *test = NULL;
    if (!py_take_keyword(parser, "while") || (test = py_named_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = colon_block(parser, py_add(parser, py_new(parser, PY_WHILE, line), test));
    return node == NULL ? py_fail(parser, mark) : else_block(parser, node);
}

static struct py_node *for_statement(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    bool is_async = py_take_keyword(parser, "async");
    struct py_node *target = NULL;
    struct py_node *iterable = NULL;
    if (!py_take_keyword(parser, "for") || (target = py_star_targets(parser)) == NULL || !py_take_keyword(parser, "in") ||
        (iterable = py_star_expressions(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_add(parser, py_new(parser, is_async ? PY_ASYNC_FOR : PY_FOR, line), target), iterable);
    node = colon_block(parser, node);
    return node == NULL ? py_fail(parser, mark) : else_block(parser, node);
}

static struct py_node *with_item(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *context = py_expression(parser);
    if (context == NULL) {
        return NULL;
    }
    struct py_node *item = py_add(parser, py_new(parser, PY_WITHITEM, context->line), context);
    size_t after = parser->position;
    struct py_node *target = py_take_keyword(parser, "as") ? py_star_target(parser) : NULL;
    if (target != NULL && (py_check_op(parser, ",") || py_check_op(parser, ")") || py_check_op(parser, ":"))) {
        return py_add(parser, item, target);
    }
    if (py_stopped(parser)) {
        return py_fail(parser, mark);
    }
    parser->position = after;
    return py_add(parser, py_new(parser, PY_WITHITEM, context->line), context);
}

static bool with_items(struct py_parser *parser, struct py_list *items)
{
    struct py_node *item = with_item(parser);
    while (item != NULL) {
        py_list_add(parser, items, item);
        size_t mark = parser->position;
        item = py_take_op(parser, ",") ? with_item(parser) : NULL;
        if (item == NULL) {
            parser->position = mark;
        }
    }
    return items->count > 0;
}

static struct py_node *with_form(struct py_parser *parser, bool parenthesized, enum py_kind kind, size_t line)
{
    size_t mark = parser->position;
    struct py_list items = {NULL, 0, 0};
    if (parenthesized && !py_take_op(parser, "(")) {
        return NULL;
    }
    if (!with_items(parser, &items)) {
        return py_fail(parser, mark);
    }
    if (parenthesized) {
        py_take_op(parser, ",");
        if (!py_take_op(parser, ")")) {
            return py_fail(parser, mark);
        }
    }
    struct py_node *node = colon_block(parser, py_add_list(parser, py_new(parser, kind, line), &items));
    return node == NULL ? py_fail(parser, mark) : node;
}

static struct py_node *with_statement(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    bool is_async = py_take_keyword(parser, "async");
    if (!py_take_keyword(parser, "with")) {
        return py_fail(parser, mark);
    }
    enum py_kind kind = is_async ? PY_ASYNC_WITH : PY_WITH;
    struct py_node *node = with_form(parser, true, kind, line);
    if (node == NULL && !py_stopped(parser)) {
        node = with_form(parser, false, kind, line);
    }
    return node == NULL ? py_fail(parser, mark) : node;
}

struct py_node *py_if_statement(struct py_parser *parser)
{
    return if_statement(parser, "if");
}

struct py_node *py_loop_statement(struct py_parser *parser)
{
    struct py_node *node = NULL;
    bool is_async = py_check_keyword(parser, "async");
    if (is_async || py_check_keyword(parser, "with")) {
        node = with_statement(parser);
    }
    if (node == NULL && !py_stopped(parser) && (is_async || py_check_keyword(parser, "for"))) {
        node = for_statement(parser);
    }
    if (node == NULL && !py_stopped(parser) && py_check_keyword(parser, "while")) {
        node = while_statement(parser);
    }
    return node;
}

static bool statement(struct py_parser *parser, struct py_list *list)
{
    if (!py_enter(parser, 1)) {
        return false;
    }
    struct py_node *node = py_compound_statement(parser);
    bool found = node != NULL;
    if (found) {
        py_list_add(parser, list, node);
    } else if (!py_stopped(parser)) {
        found = py_simple_statements(parser, list);
    }
    py_leave(parser, 1);
    return found;
}

bool py_statements(struct py_parser *parser, struct py_list *list)
{
    size_t count = list->count;
    while (statement(parser, list)) {
    }
    return list->count > count;
}

bool py_module_statements(struct py_parser *parser, struct py_list *list)
{
    size_t count = list->count;
    py_memo_restart(parser);
    while (statement(parser, list)) {
        py_memo_restart(parser);
    }
    return list->count > count;
}
