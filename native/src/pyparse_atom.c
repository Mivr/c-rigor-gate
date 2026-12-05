#include "pyparse_state.h"

static struct py_node *constant(struct py_parser *parser, enum py_constant kind, size_t line)
{
    struct py_node *node = py_new(parser, PY_CONSTANT, line);
    node->detail = (int)kind;
    return node;
}

static struct py_node *keyword_constant(struct py_parser *parser)
{
    static const char *const words[] = {"True", "False", "None"};
    static const enum py_constant kinds[] = {PY_CONSTANT_TRUE, PY_CONSTANT_FALSE, PY_CONSTANT_NONE};
    size_t line = py_line(parser);
    for (int i = 0; i < 3; i++) {
        if (py_take_keyword(parser, words[i])) {
            return constant(parser, kinds[i], line);
        }
    }
    return NULL;
}

static struct py_node *number(struct py_parser *parser)
{
    const struct py_token *token = py_peek(parser);
    if (!py_take_kind(parser, PY_TOKEN_NUMBER)) {
        return NULL;
    }
    static const enum py_constant kinds[] = {PY_CONSTANT_INT, PY_CONSTANT_FLOAT, PY_CONSTANT_COMPLEX};
    return constant(parser, kinds[token->number], token->line);
}

static void clause_conditions(struct py_parser *parser, struct py_node *clause)
{
    for (;;) {
        size_t mark = parser->position;
        struct py_node *condition = py_take_keyword(parser, "if") ? py_disjunction(parser) : NULL;
        if (condition == NULL) {
            parser->position = mark;
            return;
        }
        py_add(parser, clause, condition);
    }
}

static struct py_node *for_if_clause(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    bool is_async = py_take_keyword(parser, "async");
    struct py_node *target = NULL;
    struct py_node *iterable = NULL;
    if (!py_take_keyword(parser, "for") || (target = py_star_targets(parser)) == NULL || !py_take_keyword(parser, "in") ||
        (iterable = py_disjunction(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *clause = py_add(parser, py_add(parser, py_new(parser, PY_COMPREHENSION, line), target), iterable);
    clause->detail = is_async;
    clause_conditions(parser, clause);
    return clause;
}

bool py_for_if_clauses(struct py_parser *parser, struct py_list *list)
{
    struct py_node *clause = for_if_clause(parser);
    while (clause != NULL) {
        py_list_add(parser, list, clause);
        clause = for_if_clause(parser);
    }
    return list->count > 0;
}

static struct py_node *comprehension(struct py_parser *parser, enum py_kind kind, struct py_node *element, const char *closing)
{
    struct py_list clauses = {NULL, 0, 0};
    if (element == NULL || !py_for_if_clauses(parser, &clauses) || !py_take_op(parser, closing)) {
        return NULL;
    }
    return py_add_list(parser, py_add(parser, py_new(parser, kind, element->line), element), &clauses);
}

static struct py_node *placed(struct py_node *node, size_t line)
{
    if (node != NULL) {
        node->line = line;
        node->first_line = line;
    }
    return node;
}

struct py_node *py_genexp(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_op(parser, "(")) {
        return NULL;
    }
    struct py_node *node = comprehension(parser, PY_GENERATOR_EXP, py_unmemoized_named_expression(parser), ")");
    return node == NULL ? py_fail(parser, mark) : placed(node, line);
}

static struct py_node *sequence(struct py_parser *parser, enum py_kind kind, size_t line, const char *closing)
{
    struct py_list items = {NULL, 0, 0};
    py_star_named_expressions(parser, &items);
    if (!py_take_op(parser, closing) || (kind == PY_SET && items.count == 0)) {
        return NULL;
    }
    return py_add_list(parser, py_new(parser, kind, line), &items);
}

static struct py_node *tuple(struct py_parser *parser, size_t line)
{
    struct py_list items = {NULL, 0, 0};
    size_t mark = parser->position;
    struct py_node *first = py_star_named_expression(parser);
    if (first != NULL && py_take_op(parser, ",")) {
        py_list_add(parser, &items, first);
        if (py_enter(parser, 2)) {
            py_star_named_expressions(parser, &items);
        }
        py_leave(parser, 2);
    } else {
        parser->position = mark;
    }
    if (!py_take_op(parser, ")")) {
        return NULL;
    }
    return py_add_list(parser, py_new(parser, PY_TUPLE, line), &items);
}

static struct py_node *group(struct py_parser *parser, size_t line)
{
    struct py_node *inner = py_yield_expression(parser);
    if (inner == NULL) {
        inner = py_named_expression(parser);
    }
    if (inner == NULL || !py_take_op(parser, ")")) {
        return NULL;
    }
    inner->first_line = line;
    return inner;
}

static struct py_node *parenthesized(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    parser->position++;
    struct py_node *node = tuple(parser, line);
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark + 1;
        node = group(parser, line);
    }
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark;
        node = py_genexp(parser);
    }
    return node == NULL ? py_fail(parser, mark) : node;
}

static struct py_node *bracketed(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    parser->position++;
    struct py_node *node = sequence(parser, PY_LIST, line, "]");
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark + 1;
        node = placed(comprehension(parser, PY_LIST_COMP, py_named_expression(parser), "]"), line);
    }
    return node == NULL ? py_fail(parser, mark) : node;
}

static struct py_node *key_value(struct py_parser *parser, struct py_node **value)
{
    size_t mark = parser->position;
    struct py_node *key = py_expression(parser);
    if (key == NULL || !py_take_op(parser, ":") || (*value = py_expression(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    return key;
}

static bool dict_item(struct py_parser *parser, struct py_list *keys, struct py_list *values)
{
    size_t mark = parser->position;
    struct py_node *value = NULL;
    struct py_node *key = NULL;
    if (py_take_op(parser, "**")) {
        value = py_bitwise_or(parser);
    } else {
        key = key_value(parser, &value);
    }
    if (value == NULL) {
        parser->position = mark;
        return false;
    }
    py_list_add(parser, keys, key);
    py_list_add(parser, values, value);
    return true;
}

static struct py_node *dict(struct py_parser *parser, size_t line)
{
    struct py_list keys = {NULL, 0, 0};
    struct py_list values = {NULL, 0, 0};
    if (dict_item(parser, &keys, &values)) {
        size_t mark = parser->position;
        while (py_take_op(parser, ",") && dict_item(parser, &keys, &values)) {
            mark = parser->position;
        }
        parser->position = mark;
        py_take_op(parser, ",");
    }
    if (!py_take_op(parser, "}")) {
        return NULL;
    }
    struct py_node *node = py_add_list(parser, py_add_list(parser, py_new(parser, PY_DICT, line), &keys), &values);
    node->split = keys.count;
    return node;
}

static struct py_node *dict_comprehension(struct py_parser *parser, size_t line)
{
    struct py_node *value = NULL;
    struct py_node *key = key_value(parser, &value);
    struct py_list clauses = {NULL, 0, 0};
    if (key == NULL || !py_for_if_clauses(parser, &clauses) || !py_take_op(parser, "}")) {
        return NULL;
    }
    struct py_node *node = py_add(parser, py_add(parser, py_new(parser, PY_DICT_COMP, line), key), value);
    return py_add_list(parser, node, &clauses);
}

static struct py_node *braced(struct py_parser *parser, size_t line)
{
    size_t mark = parser->position;
    parser->position = mark + 1;
    struct py_node *node = dict(parser, line);
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark + 1;
        node = sequence(parser, PY_SET, line, "}");
    }
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark + 1;
        node = dict_comprehension(parser, line);
    }
    if (node == NULL && !py_stopped(parser)) {
        parser->position = mark + 1;
        node = placed(comprehension(parser, PY_SET_COMP, py_named_expression(parser), "}"), line);
    }
    return node == NULL ? py_fail(parser, mark) : node;
}

typedef struct py_node *display_parse(struct py_parser *parser, size_t line);

static struct py_node *weighted(struct py_parser *parser, display_parse *parse, long weight)
{
    size_t line = py_line(parser);
    struct py_node *node = py_enter(parser, weight) ? parse(parser, line) : NULL;
    py_leave(parser, weight);
    return node;
}

static struct py_node *display(struct py_parser *parser)
{
    if (py_check_op(parser, "(")) {
        return weighted(parser, parenthesized, 6);
    }
    if (py_check_op(parser, "[")) {
        return weighted(parser, bracketed, 7);
    }
    if (py_check_op(parser, "{")) {
        return weighted(parser, braced, 7);
    }
    size_t line = py_line(parser);
    return py_take_op(parser, "...") ? constant(parser, PY_CONSTANT_ELLIPSIS, line) : NULL;
}

struct py_node *py_atom(struct py_parser *parser)
{
    const struct py_token *token = py_peek(parser);
    if (py_stopped(parser)) {
        return NULL;
    }
    if (token->kind == PY_TOKEN_NAME && !token->keyword) {
        parser->position++;
        return py_name_node(parser, token);
    }
    if (token->kind == PY_TOKEN_NAME) {
        return keyword_constant(parser);
    }
    if (token->kind == PY_TOKEN_STRING || token->kind == PY_TOKEN_FSTRING_START) {
        return py_strings(parser);
    }
    if (token->kind == PY_TOKEN_NUMBER) {
        return number(parser);
    }
    return token->kind == PY_TOKEN_OPERATOR ? display(parser) : NULL;
}
