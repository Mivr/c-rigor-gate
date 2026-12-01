#include "pyparse_state.h"

static struct py_node *colon_body(struct py_parser *parser, struct py_list *body)
{
    if (!py_take_op(parser, ":") || !py_block(parser, body)) {
        return NULL;
    }
    return py_new(parser, PY_MODULE, 0);
}

static struct py_node *except_clause(struct py_parser *parser, bool star)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_list body = {NULL, 0, 0};
    if (!py_take_keyword(parser, "except") || (star && !py_take_op(parser, "*"))) {
        return py_fail(parser, mark);
    }
    struct py_node *handler = py_new(parser, PY_EXCEPT_HANDLER, line);
    struct py_node *type = py_expression(parser);
    if (type != NULL) {
        py_add(parser, handler, type);
        size_t before = parser->position;
        if (py_take_keyword(parser, "as") && py_take_name(parser) == NULL) {
            parser->position = before;
        }
    } else if (star) {
        return py_fail(parser, mark);
    }
    return colon_body(parser, &body) == NULL ? py_fail(parser, mark) : py_add_list(parser, handler, &body);
}

static bool finally_block(struct py_parser *parser, struct py_list *body)
{
    size_t mark = parser->position;
    if (py_take_keyword(parser, "finally") && colon_body(parser, body) != NULL) {
        return true;
    }
    parser->position = mark;
    body->count = 0;
    return false;
}

static void handler_tail(struct py_parser *parser, struct py_list *orelse, struct py_list *final)
{
    size_t mark = parser->position;
    if (!py_take_keyword(parser, "else") || colon_body(parser, orelse) == NULL) {
        parser->position = mark;
        orelse->count = 0;
    }
    finally_block(parser, final);
}

static bool handlers(struct py_parser *parser, struct py_list *list, struct py_list *orelse, struct py_list *final)
{
    bool star = false;
    struct py_node *handler = except_clause(parser, false);
    if (handler == NULL && !py_stopped(parser)) {
        star = true;
        handler = except_clause(parser, true);
    }
    while (handler != NULL) {
        py_list_add(parser, list, handler);
        handler = except_clause(parser, star);
    }
    if (list->count > 0) {
        handler_tail(parser, orelse, final);
    }
    return star;
}

struct try_parts {
    struct py_list body;
    struct py_list handlers;
    struct py_list orelse;
    struct py_list final;
};

static struct py_node *try_statement(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct try_parts parts = {{NULL, 0, 0}, {NULL, 0, 0}, {NULL, 0, 0}, {NULL, 0, 0}};
    if (!py_take_keyword(parser, "try") || colon_body(parser, &parts.body) == NULL) {
        return py_fail(parser, mark);
    }
    size_t after = parser->position;
    bool star = false;
    if (!finally_block(parser, &parts.final)) {
        parser->position = after;
        star = handlers(parser, &parts.handlers, &parts.orelse, &parts.final);
        if (parts.handlers.count == 0) {
            return py_fail(parser, mark);
        }
    }
    struct py_node *node = py_add_list(parser, py_new(parser, star ? PY_TRY_STAR : PY_TRY, line), &parts.body);
    py_add_list(parser, py_add_list(parser, node, &parts.handlers), &parts.orelse);
    return py_add_list(parser, node, &parts.final);
}

static bool decorators(struct py_parser *parser, struct py_list *list)
{
    for (;;) {
        size_t mark = parser->position;
        struct py_node *decorator = py_take_op(parser, "@") ? py_named_expression(parser) : NULL;
        if (decorator == NULL || !py_take_kind(parser, PY_TOKEN_NEWLINE)) {
            parser->position = mark;
            return list->count > 0;
        }
        py_list_add(parser, list, decorator);
    }
}

static struct py_node *function_head(struct py_parser *parser, struct py_list *params)
{
    size_t line = py_line(parser);
    bool is_async = py_take_keyword(parser, "async");
    const struct py_token *name = NULL;
    if (!py_take_keyword(parser, "def") || (name = py_take_name(parser)) == NULL || !py_type_params(parser, params) ||
        !py_take_op(parser, "(")) {
        return NULL;
    }
    struct py_node *node = py_named(parser, is_async ? PY_ASYNC_FUNCTION_DEF : PY_FUNCTION_DEF, name);
    node->line = line;
    struct py_node *arguments = py_parameters(parser, false);
    return arguments != NULL && py_take_op(parser, ")") ? py_add(parser, node, arguments) : NULL;
}

static struct py_node *function_body(struct py_parser *parser, const struct py_list *decorated);

static struct py_node *function_raw(struct py_parser *parser, const struct py_list *decorated)
{
    struct py_node *node = py_enter(parser, 1) ? function_body(parser, decorated) : NULL;
    py_leave(parser, 1);
    return node;
}

static struct py_node *function_body(struct py_parser *parser, const struct py_list *decorated)
{
    size_t mark = parser->position;
    struct py_list params = {NULL, 0, 0};
    struct py_list body = {NULL, 0, 0};
    struct py_node *node = function_head(parser, &params);
    struct py_node *returns = NULL;
    if (node == NULL) {
        return py_fail(parser, mark);
    }
    size_t before = parser->position;
    if (py_take_op(parser, "->") && (returns = py_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    parser->position = returns == NULL ? before : parser->position;
    if (colon_body(parser, &body) == NULL) {
        return py_fail(parser, mark);
    }
    py_add_list(parser, py_add_list(parser, node, &body), decorated);
    return py_add_list(parser, py_add(parser, node, returns), &params);
}

static struct py_node *class_bases(struct py_parser *parser, struct py_node *node, const struct py_token *name)
{
    size_t before = parser->position;
    if (!py_take_op(parser, "(")) {
        return node;
    }
    py_call_arguments(parser, node);
    if (py_take_op(parser, ")")) {
        return node;
    }
    parser->position = before;
    struct py_node *plain = py_named(parser, PY_CLASS_DEF, name);
    plain->line = node->line;
    return plain;
}

static struct py_node *class_raw(struct py_parser *parser, const struct py_list *decorated)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_list params = {NULL, 0, 0};
    struct py_list body = {NULL, 0, 0};
    const struct py_token *name = NULL;
    if (!py_take_keyword(parser, "class") || (name = py_take_name(parser)) == NULL || !py_type_params(parser, &params)) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_named(parser, PY_CLASS_DEF, name);
    node->line = line;
    node = class_bases(parser, node, name);
    if (colon_body(parser, &body) == NULL) {
        return py_fail(parser, mark);
    }
    py_add_list(parser, py_add_list(parser, node, &body), decorated);
    return py_add_list(parser, node, &params);
}

typedef struct py_node *definition_raw(struct py_parser *parser, const struct py_list *decorated);

static struct py_node *definition(struct py_parser *parser, definition_raw *raw)
{
    size_t mark = parser->position;
    struct py_list decorated = {NULL, 0, 0};
    if (decorators(parser, &decorated)) {
        struct py_node *node = raw(parser, &decorated);
        if (node != NULL || py_stopped(parser)) {
            return node;
        }
        parser->position = mark;
        decorated.count = 0;
    }
    return raw(parser, &decorated);
}

static struct py_node *function_definition(struct py_parser *parser)
{
    bool fits = py_check_keyword(parser, "def") || py_check_op(parser, "@") || py_check_keyword(parser, "async");
    return fits ? definition(parser, function_raw) : NULL;
}

static struct py_node *if_definition(struct py_parser *parser)
{
    return py_check_keyword(parser, "if") ? py_if_statement(parser) : NULL;
}

static struct py_node *class_definition(struct py_parser *parser)
{
    return py_check_keyword(parser, "class") || py_check_op(parser, "@") ? definition(parser, class_raw) : NULL;
}

static struct py_node *try_definition(struct py_parser *parser)
{
    return py_check_keyword(parser, "try") ? try_statement(parser) : NULL;
}

struct py_node *py_compound_statement(struct py_parser *parser)
{
    static py_rule *const forms[] = {function_definition, if_definition, class_definition, py_loop_statement, try_definition,
                                     py_match_statement};
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        struct py_node *node = forms[i](parser);
        if (node != NULL || py_stopped(parser)) {
            return node;
        }
    }
    return NULL;
}
