#include "pyparse_state.h"

static struct py_node *optional_child(struct py_parser *parser, struct py_node *node, py_rule *rule)
{
    size_t mark = parser->position;
    struct py_node *child = rule(parser);
    if (child == NULL) {
        parser->position = mark;
        return node;
    }
    return py_add(parser, node, child);
}

static struct py_node *weighted_star_expressions(struct py_parser *parser)
{
    return py_weighted(parser, py_star_expressions, 2);
}

static struct py_node *return_statement(struct py_parser *parser, size_t line)
{
    return optional_child(parser, py_new(parser, PY_RETURN, line), weighted_star_expressions);
}

static struct py_node *raise_statement(struct py_parser *parser, size_t line)
{
    struct py_node *node = py_new(parser, PY_RAISE, line);
    struct py_node *exception = py_expression(parser);
    if (exception == NULL) {
        return node;
    }
    py_add(parser, node, exception);
    size_t mark = parser->position;
    struct py_node *cause = py_take_keyword(parser, "from") ? py_expression(parser) : NULL;
    if (cause == NULL) {
        parser->position = mark;
        return node;
    }
    return py_add(parser, node, cause);
}

static struct py_node *names_statement(struct py_parser *parser, enum py_kind kind, size_t line)
{
    struct py_node *node = py_new(parser, kind, line);
    if (py_take_name(parser) == NULL) {
        return NULL;
    }
    for (;;) {
        size_t mark = parser->position;
        if (!py_take_op(parser, ",") || py_take_name(parser) == NULL) {
            parser->position = mark;
            return node;
        }
    }
}

static struct py_node *delete_statement(struct py_parser *parser, size_t line)
{
    struct py_list targets = {NULL, 0, 0};
    if (!py_del_targets(parser, &targets) || !(py_check_op(parser, ";") || py_peek(parser)->kind == PY_TOKEN_NEWLINE)) {
        return NULL;
    }
    return py_add_list(parser, py_new(parser, PY_DELETE, line), &targets);
}

static struct py_node *assert_statement(struct py_parser *parser, size_t line)
{
    struct py_node *test = py_expression(parser);
    if (test == NULL) {
        return NULL;
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_ASSERT, line), test);
    size_t mark = parser->position;
    struct py_node *message = py_take_op(parser, ",") ? py_expression(parser) : NULL;
    if (message == NULL) {
        parser->position = mark;
        return node;
    }
    return py_add(parser, node, message);
}

struct py_node *py_dotted_name(struct py_parser *parser)
{
    const struct py_token *name = py_take_name(parser);
    if (name == NULL) {
        return NULL;
    }
    struct py_node *node = py_named(parser, PY_ALIAS, name);
    for (;;) {
        size_t mark = parser->position;
        if (!py_take_op(parser, ".") || py_take_name(parser) == NULL) {
            parser->position = mark;
            return node;
        }
    }
}

static struct py_node *aliased(struct py_parser *parser, struct py_node *node)
{
    size_t mark = parser->position;
    if (node != NULL && py_take_keyword(parser, "as") && py_take_name(parser) == NULL) {
        parser->position = mark;
    }
    return node;
}

static struct py_node *dotted_as_name(struct py_parser *parser)
{
    return aliased(parser, py_dotted_name(parser));
}

static struct py_node *import_as_name(struct py_parser *parser)
{
    const struct py_token *name = py_take_name(parser);
    return aliased(parser, name == NULL ? NULL : py_named(parser, PY_ALIAS, name));
}

static bool aliases(struct py_parser *parser, struct py_node *node, py_rule *element)
{
    struct py_node *alias = element(parser);
    if (alias == NULL) {
        return false;
    }
    py_add(parser, node, alias);
    for (;;) {
        size_t mark = parser->position;
        alias = py_take_op(parser, ",") ? element(parser) : NULL;
        if (alias == NULL) {
            parser->position = mark;
            return true;
        }
        py_add(parser, node, alias);
    }
}

static struct py_node *import_name(struct py_parser *parser, size_t line)
{
    struct py_node *node = py_new(parser, PY_IMPORT, line);
    return aliases(parser, node, dotted_as_name) ? node : NULL;
}

static bool parenthesized_targets(struct py_parser *parser, struct py_node *node)
{
    size_t mark = parser->position;
    if (aliases(parser, node, import_as_name)) {
        py_take_op(parser, ",");
        if (py_take_op(parser, ")")) {
            return true;
        }
    }
    node->count = 0;
    parser->position = mark;
    return false;
}

static bool import_targets(struct py_parser *parser, struct py_node *node)
{
    size_t line = py_line(parser);
    if (py_take_op(parser, "(")) {
        return parenthesized_targets(parser, node);
    }
    if (aliases(parser, node, import_as_name)) {
        return !py_check_op(parser, ",");
    }
    if (py_take_op(parser, "*")) {
        py_add(parser, node, py_new(parser, PY_ALIAS, line));
        return true;
    }
    return false;
}

static struct py_node *import_from(struct py_parser *parser, size_t line)
{
    size_t dots = 0;
    while (py_take_op(parser, ".") || py_take_op(parser, "...")) {
        dots++;
    }
    size_t mark = parser->position;
    if (py_dotted_name(parser) == NULL) {
        parser->position = mark;
        if (dots == 0) {
            return NULL;
        }
    }
    struct py_node *node = py_new(parser, PY_IMPORT_FROM, line);
    if (!py_take_keyword(parser, "import") || !import_targets(parser, node)) {
        return NULL;
    }
    return node;
}

static struct py_node *pass_statement(struct py_parser *parser, size_t line)
{
    return py_new(parser, PY_PASS, line);
}

static struct py_node *break_statement(struct py_parser *parser, size_t line)
{
    return py_new(parser, PY_BREAK, line);
}

static struct py_node *continue_statement(struct py_parser *parser, size_t line)
{
    return py_new(parser, PY_CONTINUE, line);
}

static struct py_node *global_statement(struct py_parser *parser, size_t line)
{
    return names_statement(parser, PY_GLOBAL, line);
}

static struct py_node *nonlocal_statement(struct py_parser *parser, size_t line)
{
    return names_statement(parser, PY_NONLOCAL, line);
}

typedef struct py_node *keyword_parse(struct py_parser *parser, size_t line);

struct keyword_handler {
    const char *word;
    keyword_parse *parse;
};

static const struct keyword_handler handlers[] = {
    {"return", return_statement}, {"import", import_name},     {"from", import_from},
    {"raise", raise_statement},   {"pass", pass_statement},    {"del", delete_statement},
    {"assert", assert_statement}, {"break", break_statement},  {"continue", continue_statement},
    {"global", global_statement}, {"nonlocal", nonlocal_statement},
};

static struct py_node *keyword_statement_dispatch(struct py_parser *parser, const struct py_token *token, size_t line)
{
    for (size_t i = 0; i < sizeof handlers / sizeof handlers[0]; i++) {
        if (text_is(token->text, handlers[i].word)) {
            parser->position++;
            return handlers[i].parse(parser, line);
        }
    }
    return NULL;
}

struct py_node *py_keyword_statement(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    const struct py_token *token = py_peek(parser);
    if (py_stopped(parser) || token->kind != PY_TOKEN_NAME || !token->keyword) {
        return NULL;
    }
    if (text_is(token->text, "yield")) {
        struct py_node *value = py_yield_expression(parser);
        return value == NULL ? NULL : py_add(parser, py_new(parser, PY_EXPR, line), value);
    }
    struct py_node *node = keyword_statement_dispatch(parser, token, line);
    return node == NULL ? py_fail(parser, mark) : node;
}
