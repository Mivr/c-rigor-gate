#ifndef RIGOR_PYPARSE_STATE_H
#define RIGOR_PYPARSE_STATE_H

#include "pyast.h"
#include "pytoken.h"

enum py_memo_rule {
    PY_MEMO_EXPRESSION,
    PY_MEMO_DISJUNCTION,
    PY_MEMO_BITWISE_OR,
    PY_MEMO_PRIMARY,
    PY_MEMO_T_PRIMARY,
    PY_MEMO_STAR_TARGET,
    PY_MEMO_DEL_TARGET,
    PY_MEMO_BLOCK,
    PY_MEMO_STRINGS,
    PY_MEMO_NAMED_EXPRESSION,
    PY_MEMO_STAR_EXPRESSION,
    PY_MEMO_CLOSED_PATTERN,
    PY_MEMO_SIMPLE_STATEMENT,
    PY_MEMO_ARGUMENTS,
    PY_MEMO_COUNT
};

struct py_memo {
    bool done;
    size_t end;
    struct py_node *node;
};

struct py_parser {
    struct arena *arena;
    const struct py_token *tokens;
    size_t count;
    size_t position;
    bool failed;
    bool undecided;
    long depth;
    struct py_memo **memo_chunks;
    size_t memo_chunk_count;
    size_t memo_chunk_slots;
    size_t memo_base;
    size_t memo_used;
};

struct py_list {
    struct py_node **items;
    size_t count;
    size_t capacity;
};

typedef struct py_node *py_rule(struct py_parser *parser);

const struct py_token *py_peek(const struct py_parser *parser);
bool py_check_op(const struct py_parser *parser, const char *text);
bool py_take_op(struct py_parser *parser, const char *text);
bool py_check_keyword(const struct py_parser *parser, const char *text);
bool py_take_keyword(struct py_parser *parser, const char *text);
bool py_check_soft(const struct py_parser *parser, const char *text);
bool py_take_kind(struct py_parser *parser, enum py_token_kind kind);
const struct py_token *py_take_name(struct py_parser *parser);
bool py_stopped(const struct py_parser *parser);
bool py_enter(struct py_parser *parser, long weight);
void py_leave(struct py_parser *parser, long weight);
struct py_node *py_weighted(struct py_parser *parser, py_rule *rule, long weight);
struct py_node *py_fail(struct py_parser *parser, size_t mark);
struct py_node *py_memoized(struct py_parser *parser, enum py_memo_rule rule, py_rule *parse);
void py_memo_restart(struct py_parser *parser);
bool py_module_statements(struct py_parser *parser, struct py_list *list);

struct py_node *py_new(struct py_parser *parser, enum py_kind kind, size_t line);
struct py_node *py_add(struct py_parser *parser, struct py_node *node, struct py_node *child);
struct py_node *py_add_list(struct py_parser *parser, struct py_node *node, const struct py_list *list);
void py_list_add(struct py_parser *parser, struct py_list *list, struct py_node *node);
struct py_node *py_named(struct py_parser *parser, enum py_kind kind, const struct py_token *token);
struct py_node *py_name_node(struct py_parser *parser, const struct py_token *token);
size_t py_line(const struct py_parser *parser);

struct py_node *py_expression(struct py_parser *parser);
struct py_node *py_tail_expression(struct py_parser *parser);
bool py_gather(struct py_parser *parser, struct py_list *list, py_rule *element);
struct py_node *py_annotated_rhs(struct py_parser *parser);
struct py_node *py_unmemoized_named_expression(struct py_parser *parser);
struct py_node *py_named_expression(struct py_parser *parser);
struct py_node *py_star_expressions(struct py_parser *parser);
struct py_node *py_star_expression(struct py_parser *parser);
struct py_node *py_star_named_expression(struct py_parser *parser);
bool py_star_named_expressions(struct py_parser *parser, struct py_list *list);
struct py_node *py_assignment_expression(struct py_parser *parser);
struct py_node *py_disjunction(struct py_parser *parser);
struct py_node *py_bitwise_or(struct py_parser *parser);
struct py_node *py_primary(struct py_parser *parser);
struct py_node *py_atom(struct py_parser *parser);
struct py_node *py_strings(struct py_parser *parser);
struct py_node *py_yield_expression(struct py_parser *parser);
struct py_node *py_lambda(struct py_parser *parser);
struct py_node *py_genexp(struct py_parser *parser);
bool py_for_if_clauses(struct py_parser *parser, struct py_list *list);
struct py_node *py_slices(struct py_parser *parser);
struct py_node *py_call_arguments(struct py_parser *parser, struct py_node *call);
struct py_node *py_parameters(struct py_parser *parser, bool lambda);
struct py_node *py_star_targets(struct py_parser *parser);
struct py_node *py_star_target(struct py_parser *parser);
struct py_node *py_single_target(struct py_parser *parser);
struct py_node *py_single_subscript_attribute_target(struct py_parser *parser);
struct py_node *py_t_primary(struct py_parser *parser);
struct py_node *py_target_trailer(struct py_parser *parser);
bool py_del_targets(struct py_parser *parser, struct py_list *list);
struct py_node *py_simple_statement(struct py_parser *parser);
bool py_simple_statements(struct py_parser *parser, struct py_list *list);
bool py_statements(struct py_parser *parser, struct py_list *list);
bool py_block(struct py_parser *parser, struct py_list *list);
struct py_node *py_compound_statement(struct py_parser *parser);
struct py_node *py_if_statement(struct py_parser *parser);
struct py_node *py_loop_statement(struct py_parser *parser);
struct py_node *py_match_statement(struct py_parser *parser);
struct py_node *py_pattern_literal(struct py_parser *parser, bool *singleton);
bool py_type_params(struct py_parser *parser, struct py_list *list);
struct py_node *py_dotted_name(struct py_parser *parser);
struct py_node *py_strings_value(struct py_parser *parser);

#endif
