#include "pyparse_state.h"

static const char *const augmented_operators[] = {"+=", "-=", "*=", "@=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", "**=", "//="};

struct py_node *py_annotated_rhs(struct py_parser *parser)
{
    struct py_node *value = py_yield_expression(parser);
    return value != NULL || py_stopped(parser) ? value : py_star_expressions(parser);
}

static struct py_node *annotation_target(struct py_parser *parser)
{
    size_t mark = parser->position;
    const struct py_token *name = py_take_name(parser);
    if (name != NULL && py_check_op(parser, ":")) {
        return py_name_node(parser, name);
    }
    parser->position = mark;
    if (py_take_op(parser, "(")) {
        struct py_node *inner = py_single_target(parser);
        if (inner != NULL && py_take_op(parser, ")")) {
            return py_check_op(parser, ":") ? inner : py_fail(parser, mark);
        }
        parser->position = mark;
    }
    struct py_node *target = py_single_subscript_attribute_target(parser);
    return target != NULL && py_check_op(parser, ":") ? target : py_fail(parser, mark);
}

static struct py_node *annotated_assignment(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    struct py_node *target = annotation_target(parser);
    struct py_node *annotation = NULL;
    if (target == NULL || !py_take_op(parser, ":") || (annotation = py_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_add(parser, py_new(parser, PY_ANN_ASSIGN, line), target), annotation);
    size_t before = parser->position;
    struct py_node *value = py_take_op(parser, "=") ? py_annotated_rhs(parser) : NULL;
    if (value == NULL) {
        parser->position = before;
        return node;
    }
    return py_add(parser, node, value);
}

static struct py_node *plain_assignment(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    struct py_list targets = {NULL, 0, 0};
    for (;;) {
        size_t before = parser->position;
        struct py_node *target = py_star_targets(parser);
        if (target == NULL || !py_take_op(parser, "=")) {
            parser->position = before;
            break;
        }
        py_list_add(parser, &targets, target);
    }
    struct py_node *value = targets.count == 0 ? NULL : py_weighted(parser, py_annotated_rhs, 2);
    if (value == NULL || py_check_op(parser, "=")) {
        return py_fail(parser, mark);
    }
    return py_add(parser, py_add_list(parser, py_new(parser, PY_ASSIGN, line), &targets), value);
}

static bool augmented_operator(struct py_parser *parser)
{
    for (size_t i = 0; i < sizeof augmented_operators / sizeof augmented_operators[0]; i++) {
        if (py_take_op(parser, augmented_operators[i])) {
            return true;
        }
    }
    return false;
}

static struct py_node *augmented_assignment(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    struct py_node *target = py_single_target(parser);
    struct py_node *value = NULL;
    if (target == NULL || !augmented_operator(parser) || (value = py_annotated_rhs(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    return py_add(parser, py_add(parser, py_new(parser, PY_AUG_ASSIGN, line), target), value);
}

static struct py_node *assignment(struct py_parser *parser, size_t line)
{
    struct py_node *node = annotated_assignment(parser, line);
    if (node == NULL && !py_stopped(parser)) {
        node = plain_assignment(parser, line);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = augmented_assignment(parser, line);
    }
    return node;
}

static struct py_node *type_param(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    enum py_kind kind = py_take_op(parser, "*") ? PY_TYPE_VAR_TUPLE : py_take_op(parser, "**") ? PY_PARAM_SPEC : PY_TYPE_VAR;
    const struct py_token *name = py_take_name(parser);
    if (name == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_named(parser, kind, name);
    node->line = line;
    size_t before = parser->position;
    struct py_node *bound = py_take_op(parser, ":") ? py_expression(parser) : NULL;
    if (bound != NULL && kind != PY_TYPE_VAR) {
        parser->failed = true;
        return NULL;
    }
    if (bound == NULL) {
        parser->position = before;
        return node;
    }
    return py_add(parser, node, bound);
}

bool py_type_params(struct py_parser *parser, struct py_list *list)
{
    size_t mark = parser->position;
    if (!py_take_op(parser, "[")) {
        return true;
    }
    struct py_node *node = type_param(parser);
    while (node != NULL) {
        py_list_add(parser, list, node);
        size_t before = parser->position;
        node = py_take_op(parser, ",") ? type_param(parser) : NULL;
        if (node == NULL) {
            parser->position = before;
        }
    }
    py_take_op(parser, ",");
    if (list->count == 0 || !py_take_op(parser, "]")) {
        parser->position = mark;
        return false;
    }
    return true;
}

static struct py_node *type_alias(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    struct py_list params = {NULL, 0, 0};
    const struct py_token *name = NULL;
    struct py_node *value = NULL;
    if (!py_check_soft(parser, "type")) {
        return NULL;
    }
    parser->position++;
    if ((name = py_take_name(parser)) == NULL || !py_type_params(parser, &params) || !py_take_op(parser, "=") ||
        (value = py_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_TYPE_ALIAS, line), py_name_node(parser, name));
    return py_add(parser, py_add_list(parser, node, &params), value);
}

static struct py_node *expression_statement(struct py_parser *parser, size_t line)
{
    struct py_node *value = py_star_expressions(parser);
    return value == NULL ? NULL : py_add(parser, py_new(parser, PY_EXPR, line), value);
}

struct py_node *py_keyword_statement(struct py_parser *parser, size_t line);

static struct py_node *simple_statement_body(struct py_parser *parser)
{
    size_t line = py_line(parser);
    struct py_node *node = assignment(parser, line);
    if (node == NULL && !py_stopped(parser)) {
        node = type_alias(parser, line);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = expression_statement(parser, line);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = py_keyword_statement(parser, line);
    }
    return node;
}

static struct py_node *simple_statement_memo(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_SIMPLE_STATEMENT, simple_statement_body);
}

struct py_node *py_simple_statement(struct py_parser *parser)
{
    return py_weighted(parser, simple_statement_memo, 7);
}

bool py_simple_statements(struct py_parser *parser, struct py_list *list)
{
    size_t mark = parser->position;
    size_t count = list->count;
    struct py_node *node = py_simple_statement(parser);
    while (node != NULL) {
        py_list_add(parser, list, node);
        size_t before = parser->position;
        node = py_take_op(parser, ";") ? py_simple_statement(parser) : NULL;
        if (node == NULL) {
            parser->position = before;
        }
    }
    py_take_op(parser, ";");
    if (list->count == count || !py_take_kind(parser, PY_TOKEN_NEWLINE)) {
        list->count = count;
        parser->position = mark;
        return false;
    }
    return true;
}
