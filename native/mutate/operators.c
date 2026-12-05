#include "operators.h"

#include "hidden.h"
#include "pytext.h"

enum { MOST_REPLACEMENTS = 2, TERNARY_OPERANDS = 3 };

struct operator_row {
    enum mutation mutation;
    const char *opcode;
    const char *replacements[MOST_REPLACEMENTS];
};

static const struct operator_row binary_rows[] = {
    {MUTATION_RELATIONAL, "<", {"<=", ">="}},  {MUTATION_RELATIONAL, "<=", {"<", ">"}},   {MUTATION_RELATIONAL, ">", {">=", "<="}},
    {MUTATION_RELATIONAL, ">=", {">", "<"}},   {MUTATION_RELATIONAL, "==", {"!=", NULL}}, {MUTATION_RELATIONAL, "!=", {"==", NULL}},
    {MUTATION_ARITHMETIC, "+", {"-", NULL}},   {MUTATION_ARITHMETIC, "-", {"+", NULL}},   {MUTATION_ARITHMETIC, "*", {"/", NULL}},
    {MUTATION_ARITHMETIC, "/", {"*", NULL}},   {MUTATION_ARITHMETIC, "%", {"*", NULL}},   {MUTATION_ARITHMETIC, "<<", {">>", NULL}},
    {MUTATION_ARITHMETIC, ">>", {"<<", NULL}}, {MUTATION_ARITHMETIC, "&", {"|", NULL}},   {MUTATION_ARITHMETIC, "|", {"&", NULL}},
    {MUTATION_ARITHMETIC, "^", {"&", NULL}},   {MUTATION_LOGICAL, "&&", {"||", NULL}},    {MUTATION_LOGICAL, "||", {"&&", NULL}},
};

static const struct operator_row compound_rows[] = {
    {MUTATION_COMPOUND_ASSIGNMENT, "+=", {"-=", NULL}},   {MUTATION_COMPOUND_ASSIGNMENT, "-=", {"+=", NULL}},
    {MUTATION_COMPOUND_ASSIGNMENT, "*=", {"/=", NULL}},   {MUTATION_COMPOUND_ASSIGNMENT, "/=", {"*=", NULL}},
    {MUTATION_COMPOUND_ASSIGNMENT, "%=", {"*=", NULL}},   {MUTATION_COMPOUND_ASSIGNMENT, "<<=", {">>=", NULL}},
    {MUTATION_COMPOUND_ASSIGNMENT, ">>=", {"<<=", NULL}}, {MUTATION_COMPOUND_ASSIGNMENT, "&=", {"|=", NULL}},
    {MUTATION_COMPOUND_ASSIGNMENT, "|=", {"&=", NULL}},   {MUTATION_COMPOUND_ASSIGNMENT, "^=", {"&=", NULL}},
};

static const struct operator_row *row_of(const struct operator_row *rows, size_t count, struct text opcode)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(opcode, rows[i].opcode)) {
            return &rows[i];
        }
    }
    return NULL;
}

static struct span operand_span(const struct ast_node *node)
{
    return node->span.known ? node->span : node->shown;
}

static void operator_between(struct generator *generator, const struct function_scope *function, const struct ast_node *node,
                             const struct operator_row *row)
{
    if (node->child_count != 2) {
        return;
    }
    struct span left = operand_span(&node->children[0]);
    struct span right = operand_span(&node->children[1]);
    if (!left.known || !right.known) {
        hidden_note_operator(generator, function->name, node, (struct sought_operator){.opcode = row->opcode});
        return;
    }
    struct span found = source_token_between(&generator->source, left.end, right.begin, text_of(row->opcode));
    if (!found.known) {
        hidden_note_operator(generator, function->name, node, (struct sought_operator){row->opcode, left});
        return;
    }
    for (size_t i = 0; i < MOST_REPLACEMENTS && row->replacements[i] != NULL; i++) {
        generator_add(generator, function, (struct change){row->mutation, found, text_of(row->replacements[i])});
    }
}

static bool is_pointerish(struct work work, const struct ast_node *node)
{
    const struct json_value *type = ast_object(work, node->json, "type");
    struct text written = ast_text(work, type, "qualType");
    struct text desugared = ast_text(work, type, "desugaredQualType");
    bool pointer = text_contains(written, "*") || text_contains(desugared, "*");
    return pointer || text_contains(written, "[") || text_contains(desugared, "[");
}

static bool has_pointer_operand(struct work work, const struct ast_node *node)
{
    for (size_t i = 0; i < node->child_count; i++) {
        if (is_pointerish(work, &node->children[i])) {
            return true;
        }
    }
    return false;
}

void operators_binary(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    struct text opcode = ast_text(generator->work, node->json, "opcode");
    const struct operator_row *row = row_of(binary_rows, sizeof binary_rows / sizeof binary_rows[0], opcode);
    bool additive = text_is(opcode, "+") || text_is(opcode, "-");
    if (row != NULL && (!additive || !has_pointer_operand(generator->work, node))) {
        operator_between(generator, function, node, row);
    }
}

void operators_compound(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    struct text opcode = ast_text(generator->work, node->json, "opcode");
    const struct operator_row *row = row_of(compound_rows, sizeof compound_rows / sizeof compound_rows[0], opcode);
    if (row != NULL) {
        operator_between(generator, function, node, row);
    }
}

void operators_ternary(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    static const char *const marks[] = {"?", ":"};
    bool known = node->child_count == TERNARY_OPERANDS;
    for (size_t i = 0; known && i < TERNARY_OPERANDS; i++) {
        known = operand_span(&node->children[i]).known;
    }
    if (!known) {
        hidden_note_operator(generator, function->name, node, (struct sought_operator){.opcode = "?:"});
        return;
    }
    for (size_t i = 0; i + 1 < TERNARY_OPERANDS; i++) {
        struct span left = operand_span(&node->children[i]);
        size_t stop = operand_span(&node->children[i + 1]).begin;
        if (!source_token_between(&generator->source, left.end, stop, text_of(marks[i])).known) {
            hidden_note_operator(generator, function->name, node, (struct sought_operator){marks[i], left});
            return;
        }
    }
}

static void step(struct generator *generator, const struct function_scope *function, const struct ast_node *node, bool increments)
{
    const struct json_value *postfix = ast_member(node->json, "isPostfix");
    struct span token = {true, node->span.begin, node->span.begin + 2};
    if (postfix != NULL && json_is_truthy(postfix)) {
        token = (struct span){node->span.end >= 2, node->span.end - 2, node->span.end};
    }
    if (token.known && source_has(&generator->source, token.begin, text_of(increments ? "++" : "--"))) {
        generator_add(generator, function, (struct change){MUTATION_INCREMENT, token, text_of(increments ? "--" : "++")});
    }
}

void operators_unary(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    struct text opcode = ast_text(generator->work, node->json, "opcode");
    struct span first = {true, node->span.begin, node->span.begin + 1};
    if (text_is(opcode, "!") && source_has(&generator->source, first.begin, text_of("!"))) {
        generator_add(generator, function, (struct change){MUTATION_NOT_REMOVAL, first, text_of("")});
    }
    if (text_is(opcode, "++") || text_is(opcode, "--")) {
        step(generator, function, node, text_is(opcode, "++"));
    }
}
