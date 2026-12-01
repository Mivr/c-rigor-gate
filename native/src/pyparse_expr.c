#include "pyparse_state.h"

struct binary_level {
    const char *const *operators;
    const enum py_operator *kinds;
    size_t count;
};

static const char *const or_operators[] = {"|"};
static const char *const xor_operators[] = {"^"};
static const char *const and_operators[] = {"&"};
static const char *const shift_operators[] = {"<<", ">>"};
static const char *const sum_operators[] = {"+", "-"};
static const char *const term_operators[] = {"*", "/", "//", "%", "@"};
static const enum py_operator or_kinds[] = {PY_BIT_OR};
static const enum py_operator xor_kinds[] = {PY_BIT_XOR};
static const enum py_operator and_kinds[] = {PY_BIT_AND};
static const enum py_operator shift_kinds[] = {PY_LSHIFT, PY_RSHIFT};
static const enum py_operator sum_kinds[] = {PY_ADD, PY_SUB};
static const enum py_operator term_kinds[] = {PY_MULT, PY_DIV, PY_FLOOR_DIV, PY_MOD, PY_MAT_MULT};
static const struct binary_level levels[] = {
    {or_operators, or_kinds, 1},       {xor_operators, xor_kinds, 1}, {and_operators, and_kinds, 1},
    {shift_operators, shift_kinds, 2}, {sum_operators, sum_kinds, 2}, {term_operators, term_kinds, 5},
};
enum { LEVEL_COUNT = 6 };

static struct py_node *factor(struct py_parser *parser);

static struct py_node *binary_operand(struct py_parser *parser, size_t level)
{
    return level + 1 < LEVEL_COUNT ? NULL : factor(parser);
}

static struct py_node *binary(struct py_parser *parser, size_t level);

static struct py_node *next_operand(struct py_parser *parser, size_t level)
{
    return level + 1 < LEVEL_COUNT ? binary(parser, level + 1) : binary_operand(parser, level);
}

static int binary_operator(struct py_parser *parser, size_t level)
{
    for (size_t i = 0; i < levels[level].count; i++) {
        if (py_take_op(parser, levels[level].operators[i])) {
            return (int)levels[level].kinds[i];
        }
    }
    return -1;
}

static struct py_node *binary(struct py_parser *parser, size_t level)
{
    struct py_node *left = next_operand(parser, level);
    while (left != NULL) {
        size_t mark = parser->position;
        int kind = binary_operator(parser, level);
        struct py_node *right = kind < 0 ? NULL : next_operand(parser, level);
        if (right == NULL) {
            parser->position = mark;
            break;
        }
        struct py_node *node = py_new(parser, PY_BIN_OP, left->first_line);
        node->detail = kind;
        left = py_add(parser, py_add(parser, node, left), right);
    }
    return left;
}

static struct py_node *bitwise_or_body(struct py_parser *parser)
{
    return binary(parser, 0);
}

struct py_node *py_bitwise_or(struct py_parser *parser)
{
    if (!py_enter(parser, 12)) {
        return NULL;
    }
    struct py_node *node = py_memoized(parser, PY_MEMO_BITWISE_OR, bitwise_or_body);
    py_leave(parser, 12);
    return node;
}

static struct py_node *await_primary(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (py_take_keyword(parser, "await")) {
        struct py_node *value = py_primary(parser);
        return value == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_AWAIT, line), value);
    }
    return py_primary(parser);
}

static struct py_node *power(struct py_parser *parser)
{
    struct py_node *left = await_primary(parser);
    size_t mark = parser->position;
    if (left == NULL || !py_take_op(parser, "**")) {
        return left;
    }
    struct py_node *right = py_enter(parser, 1) ? factor(parser) : NULL;
    py_leave(parser, 1);
    if (right == NULL) {
        parser->position = mark;
        return left;
    }
    struct py_node *node = py_new(parser, PY_BIN_OP, left->first_line);
    node->detail = PY_POW;
    return py_add(parser, py_add(parser, node, left), right);
}

static int unary_operator(struct py_parser *parser)
{
    static const char *const operators[] = {"+", "-", "~"};
    for (int i = 0; i < 3; i++) {
        if (py_take_op(parser, operators[i])) {
            return i;
        }
    }
    return -1;
}

static struct py_node *factor(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_enter(parser, 1)) {
        return NULL;
    }
    int kind = unary_operator(parser);
    struct py_node *operand = kind < 0 ? power(parser) : factor(parser);
    py_leave(parser, 1);
    if (operand == NULL || kind < 0) {
        return operand == NULL ? py_fail(parser, mark) : operand;
    }
    struct py_node *node = py_new(parser, PY_UNARY_OP, line);
    node->detail = kind;
    return py_add(parser, node, operand);
}

static bool compare_operator(struct py_parser *parser)
{
    static const char *const operators[] = {"==", "!=", "<=", "<", ">=", ">"};
    for (int i = 0; i < 6; i++) {
        if (py_take_op(parser, operators[i])) {
            return true;
        }
    }
    size_t mark = parser->position;
    if (py_take_keyword(parser, "not")) {
        if (py_take_keyword(parser, "in")) {
            return true;
        }
        parser->position = mark;
        return false;
    }
    if (py_take_keyword(parser, "is")) {
        py_take_keyword(parser, "not");
        return true;
    }
    return py_take_keyword(parser, "in");
}

static struct py_node *comparison(struct py_parser *parser)
{
    struct py_node *left = py_bitwise_or(parser);
    struct py_node *node = NULL;
    while (left != NULL) {
        size_t mark = parser->position;
        struct py_node *right = compare_operator(parser) ? py_bitwise_or(parser) : NULL;
        if (right == NULL) {
            parser->position = mark;
            break;
        }
        node = node != NULL ? node : py_add(parser, py_new(parser, PY_COMPARE, left->first_line), left);
        py_add(parser, node, right);
    }
    return node != NULL ? node : left;
}

static struct py_node *inversion(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_enter(parser, 1)) {
        return NULL;
    }
    struct py_node *node = NULL;
    if (py_take_keyword(parser, "not")) {
        struct py_node *operand = inversion(parser);
        node = operand == NULL ? py_fail(parser, mark) : py_add(parser, py_new(parser, PY_UNARY_OP, line), operand);
    } else {
        node = py_weighted(parser, comparison, 1);
    }
    py_leave(parser, 1);
    return node;
}

static struct py_node *boolean(struct py_parser *parser, const char *keyword, py_rule *operand)
{
    struct py_node *first = operand(parser);
    struct py_node *node = NULL;
    while (first != NULL) {
        size_t mark = parser->position;
        struct py_node *next = py_take_keyword(parser, keyword) ? operand(parser) : NULL;
        if (next == NULL) {
            parser->position = mark;
            break;
        }
        node = node != NULL ? node : py_add(parser, py_new(parser, PY_BOOL_OP, first->first_line), first);
        py_add(parser, node, next);
    }
    return node != NULL ? node : first;
}

static struct py_node *conjunction(struct py_parser *parser)
{
    return boolean(parser, "and", inversion);
}

static struct py_node *disjunction_body(struct py_parser *parser)
{
    return boolean(parser, "or", conjunction);
}

struct py_node *py_disjunction(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_DISJUNCTION, disjunction_body);
}

static struct py_node *conditional(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *body = py_disjunction(parser);
    struct py_node *test = NULL;
    if (body == NULL || !py_take_keyword(parser, "if") || (test = py_disjunction(parser)) == NULL ||
        !py_take_keyword(parser, "else")) {
        return py_fail(parser, mark);
    }
    struct py_node *orelse = py_tail_expression(parser);
    if (orelse == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_new(parser, PY_IF_EXP, body->first_line);
    return py_add(parser, py_add(parser, py_add(parser, node, test), body), orelse);
}

static struct py_node *expression_body(struct py_parser *parser)
{
    struct py_node *node = conditional(parser);
    if (node == NULL && !py_stopped(parser)) {
        node = py_disjunction(parser);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = py_lambda(parser);
    }
    return node;
}

static struct py_node *expression_memo(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_EXPRESSION, expression_body);
}

struct py_node *py_expression(struct py_parser *parser)
{
    return py_weighted(parser, expression_memo, 3);
}

struct py_node *py_tail_expression(struct py_parser *parser)
{
    return py_weighted(parser, expression_memo, 1);
}
