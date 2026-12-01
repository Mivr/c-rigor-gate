#include "pyparse_state.h"

static struct py_node *pattern(struct py_parser *parser);

static bool soft_keyword(struct py_parser *parser, const char *word)
{
    if (!py_check_soft(parser, word)) {
        return false;
    }
    parser->position++;
    return true;
}

static bool capture_lookahead(const struct py_parser *parser)
{
    return py_check_op(parser, ".") || py_check_op(parser, "(") || py_check_op(parser, "=");
}

static const struct py_token *capture_target(struct py_parser *parser)
{
    size_t mark = parser->position;
    if (py_check_soft(parser, "_")) {
        return NULL;
    }
    const struct py_token *name = py_take_name(parser);
    if (name == NULL || capture_lookahead(parser)) {
        parser->position = mark;
        return NULL;
    }
    return name;
}

static struct py_node *dotted(struct py_parser *parser, bool *has_dot)
{
    const struct py_token *name = py_take_name(parser);
    *has_dot = false;
    if (name == NULL) {
        return NULL;
    }
    struct py_node *node = py_name_node(parser, name);
    for (;;) {
        size_t mark = parser->position;
        const struct py_token *part = py_take_op(parser, ".") ? py_take_name(parser) : NULL;
        if (part == NULL) {
            parser->position = mark;
            return node;
        }
        *has_dot = true;
        node = py_add(parser, py_new(parser, PY_ATTRIBUTE, node->line), node);
        node->has_text = true;
        node->text = part->name;
    }
}

static struct py_node *wrap(struct py_parser *parser, enum py_kind kind, struct py_node *child)
{
    struct py_node *node = py_new(parser, kind, child->line);
    return py_add(parser, node, child);
}

static struct py_node *literal_pattern(struct py_parser *parser)
{
    bool singleton = false;
    struct py_node *node = py_pattern_literal(parser, &singleton);
    if (node == NULL) {
        return NULL;
    }
    return singleton ? py_new(parser, PY_MATCH_SINGLETON, node->line) : wrap(parser, PY_MATCH_VALUE, node);
}

static struct py_node *name_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    const struct py_token *target = capture_target(parser);
    if (target != NULL) {
        return py_named(parser, PY_MATCH_AS, target);
    }
    if (soft_keyword(parser, "_")) {
        return py_new(parser, PY_MATCH_AS, line);
    }
    bool has_dot = false;
    struct py_node *value = dotted(parser, &has_dot);
    if (value != NULL && has_dot && !capture_lookahead(parser)) {
        return wrap(parser, PY_MATCH_VALUE, value);
    }
    return py_fail(parser, mark);
}

static struct py_node *star_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_op(parser, "*")) {
        return NULL;
    }
    const struct py_token *target = capture_target(parser);
    if (target != NULL) {
        return py_named(parser, PY_MATCH_STAR, target);
    }
    return soft_keyword(parser, "_") ? py_new(parser, PY_MATCH_STAR, line) : py_fail(parser, mark);
}

static struct py_node *maybe_star_pattern(struct py_parser *parser)
{
    struct py_node *node = star_pattern(parser);
    return node != NULL || py_stopped(parser) ? node : pattern(parser);
}

static size_t pattern_run(struct py_parser *parser, struct py_node *owner, py_rule *element)
{
    size_t taken = 0;
    for (;;) {
        size_t mark = parser->position;
        struct py_node *node = taken > 0 && !py_take_op(parser, ",") ? NULL : element(parser);
        if (node == NULL) {
            parser->position = mark;
            return taken;
        }
        py_add(parser, owner, node);
        taken++;
    }
}

static struct py_node *open_sequence(struct py_parser *parser, struct py_node *owner)
{
    size_t mark = parser->position;
    struct py_node *first = maybe_star_pattern(parser);
    if (first == NULL || !py_take_op(parser, ",")) {
        return py_fail(parser, mark);
    }
    py_add(parser, owner, first);
    if (pattern_run(parser, owner, maybe_star_pattern) > 0) {
        py_take_op(parser, ",");
    }
    return owner;
}

static struct py_node *sequence_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *node = py_new(parser, PY_MATCH_SEQUENCE, py_line(parser));
    if (py_take_op(parser, "[")) {
        if (pattern_run(parser, node, maybe_star_pattern) > 0) {
            py_take_op(parser, ",");
        }
        return py_take_op(parser, "]") ? node : py_fail(parser, mark);
    }
    if (!py_take_op(parser, "(")) {
        return NULL;
    }
    struct py_node *inner = pattern(parser);
    if (inner != NULL && py_take_op(parser, ")")) {
        return inner;
    }
    parser->position = mark + 1;
    open_sequence(parser, node);
    return py_take_op(parser, ")") ? node : py_fail(parser, mark);
}

static struct py_node *key_value(struct py_parser *parser)
{
    size_t mark = parser->position;
    bool singleton = false;
    bool has_dot = false;
    struct py_node *key = py_pattern_literal(parser, &singleton);
    if (key == NULL && !py_stopped(parser)) {
        key = dotted(parser, &has_dot);
        key = has_dot ? key : NULL;
    }
    struct py_node *value = NULL;
    if (key == NULL || !py_take_op(parser, ":") || (value = pattern(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *pair = py_new(parser, PY_MODULE, key->line);
    return py_add(parser, py_add(parser, pair, key), value);
}

static bool double_star(struct py_parser *parser)
{
    size_t mark = parser->position;
    if (py_take_op(parser, "**") && capture_target(parser) != NULL) {
        py_take_op(parser, ",");
        if (py_take_op(parser, "}")) {
            return true;
        }
    }
    parser->position = mark;
    return false;
}

static bool mapping_tail(struct py_parser *parser)
{
    size_t after = parser->position;
    if (py_take_op(parser, ",") && double_star(parser)) {
        return true;
    }
    parser->position = after;
    py_take_op(parser, ",");
    return py_take_op(parser, "}");
}

static void mapping_fill(struct py_parser *parser, struct py_node *node, const struct py_node *pairs)
{
    for (size_t i = 0; i < pairs->count; i++) {
        py_add(parser, node, pairs->items[i]->items[0]);
    }
    for (size_t i = 0; i < pairs->count; i++) {
        py_add(parser, node, pairs->items[i]->items[1]);
    }
}

static struct py_node *mapping_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *pairs = py_new(parser, PY_MODULE, py_line(parser));
    if (!py_take_op(parser, "{")) {
        return NULL;
    }
    struct py_node *node = py_new(parser, PY_MATCH_MAPPING, pairs->line);
    if (py_take_op(parser, "}") || double_star(parser)) {
        return node;
    }
    if (pattern_run(parser, pairs, key_value) == 0 || !mapping_tail(parser)) {
        return py_fail(parser, mark);
    }
    mapping_fill(parser, node, pairs);
    return node;
}

static struct py_node *keyword_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    const struct py_token *name = py_take_name(parser);
    struct py_node *value = NULL;
    if (name == NULL || !py_take_op(parser, "=") || (value = pattern(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    return value;
}

static bool close_class(struct py_parser *parser)
{
    py_take_op(parser, ",");
    return py_take_op(parser, ")");
}

static bool positional_class_arguments(struct py_parser *parser, struct py_node *node)
{
    size_t mark = parser->position;
    size_t count = node->count;
    if (pattern_run(parser, node, pattern) == 0) {
        return false;
    }
    size_t after = parser->position;
    size_t positional = node->count;
    if (py_take_op(parser, ",") && pattern_run(parser, node, keyword_pattern) > 0 && close_class(parser)) {
        return true;
    }
    parser->position = after;
    node->count = positional;
    if (close_class(parser)) {
        return true;
    }
    parser->position = mark;
    node->count = count;
    return false;
}

static bool class_arguments(struct py_parser *parser, struct py_node *node)
{
    size_t mark = parser->position;
    size_t count = node->count;
    if (positional_class_arguments(parser, node) || py_stopped(parser)) {
        return !py_stopped(parser);
    }
    if (pattern_run(parser, node, keyword_pattern) > 0 && close_class(parser)) {
        return true;
    }
    parser->position = mark;
    node->count = count;
    return false;
}

static struct py_node *class_pattern(struct py_parser *parser)
{
    size_t mark = parser->position;
    bool has_dot = false;
    struct py_node *name = dotted(parser, &has_dot);
    if (name == NULL || !py_take_op(parser, "(")) {
        return py_fail(parser, mark);
    }
    struct py_node *node = wrap(parser, PY_MATCH_CLASS, name);
    if (py_take_op(parser, ")") || class_arguments(parser, node)) {
        return node;
    }
    return py_fail(parser, mark);
}

static struct py_node *closed_pattern_body(struct py_parser *parser)
{
    struct py_node *node = literal_pattern(parser);
    if (node == NULL && !py_stopped(parser)) {
        node = name_pattern(parser);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = sequence_pattern(parser);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = mapping_pattern(parser);
    }
    if (node == NULL && !py_stopped(parser)) {
        node = class_pattern(parser);
    }
    return node;
}

static struct py_node *closed_pattern(struct py_parser *parser)
{
    if (!py_enter(parser, 1)) {
        return NULL;
    }
    struct py_node *node = py_memoized(parser, PY_MEMO_CLOSED_PATTERN, closed_pattern_body);
    py_leave(parser, 1);
    return node;
}

static struct py_node *or_pattern(struct py_parser *parser)
{
    struct py_node *first = closed_pattern(parser);
    struct py_node *node = NULL;
    while (first != NULL) {
        size_t mark = parser->position;
        struct py_node *next = py_take_op(parser, "|") ? closed_pattern(parser) : NULL;
        if (next == NULL) {
            parser->position = mark;
            break;
        }
        node = node != NULL ? node : wrap(parser, PY_MATCH_OR, first);
        py_add(parser, node, next);
    }
    return node != NULL ? node : first;
}

static struct py_node *pattern(struct py_parser *parser)
{
    struct py_node *inner = or_pattern(parser);
    size_t mark = parser->position;
    const struct py_token *name = NULL;
    if (inner == NULL || !py_take_keyword(parser, "as") || (name = capture_target(parser)) == NULL) {
        parser->position = mark;
        return inner;
    }
    struct py_node *node = py_add(parser, py_named(parser, PY_MATCH_AS, name), inner);
    node->line = inner->line;
    return node;
}

static struct py_node *patterns(struct py_parser *parser)
{
    struct py_node *node = open_sequence(parser, py_new(parser, PY_MATCH_SEQUENCE, py_line(parser)));
    return node != NULL || py_stopped(parser) ? node : pattern(parser);
}

static struct py_node *case_block(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *found = NULL;
    struct py_list body = {NULL, 0, 0};
    if (!soft_keyword(parser, "case") || (found = patterns(parser)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_MATCH_CASE, line), found);
    size_t before = parser->position;
    struct py_node *guard = py_take_keyword(parser, "if") ? py_named_expression(parser) : NULL;
    if (guard == NULL) {
        parser->position = before;
    }
    if (!py_take_op(parser, ":") || !py_block(parser, &body)) {
        return py_fail(parser, mark);
    }
    return py_add_list(parser, py_add(parser, node, guard), &body);
}

static struct py_node *subject(struct py_parser *parser)
{
    size_t mark = parser->position;
    struct py_node *first = py_star_named_expression(parser);
    if (first != NULL && py_take_op(parser, ",")) {
        struct py_list items = {NULL, 0, 0};
        py_list_add(parser, &items, first);
        py_star_named_expressions(parser, &items);
        return py_add_list(parser, py_new(parser, PY_TUPLE, first->line), &items);
    }
    parser->position = mark;
    return py_named_expression(parser);
}

struct py_node *py_match_statement(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *value = NULL;
    if (!soft_keyword(parser, "match") || (value = subject(parser)) == NULL || !py_take_op(parser, ":") ||
        !py_take_kind(parser, PY_TOKEN_NEWLINE) || !py_take_kind(parser, PY_TOKEN_INDENT)) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_MATCH, line), value);
    struct py_node *found = case_block(parser);
    while (found != NULL) {
        py_add(parser, node, found);
        found = case_block(parser);
    }
    if (node->count == 1 || !py_take_kind(parser, PY_TOKEN_DEDENT)) {
        return py_fail(parser, mark);
    }
    return node;
}
