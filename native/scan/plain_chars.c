#include "expression_facts.h"

#include "expressions.h"
#include "pytext.h"
#include "sites.h"

struct visit {
    const struct node *node;
    const struct node *parent;
};

struct character_use {
    const struct node *parent;
    const struct node *node;
    struct text operator;
};

static bool is_one_of(struct text value, const char *const *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(value, words[i])) {
            return true;
        }
    }
    return false;
}

static struct text unqualified_type(struct arena *arena, const struct node *node)
{
    static const char *const qualifiers[] = {"const ", "volatile ", "restrict "};
    struct text type = node_type(node);
    for (size_t i = 0; i < sizeof qualifiers / sizeof qualifiers[0]; i++) {
        if (text_contains(type, qualifiers[i])) {
            type = text_replace_all(arena, type, text_of(qualifiers[i]), text_of(""));
        }
    }
    return pytext_strip(type);
}

static bool is_plain_char(struct arena *arena, const struct node *node)
{
    return text_is(unqualified_type(arena, node), "char");
}

static const struct node *first_operand(const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i])) {
            return node->inner[i];
        }
    }
    return NULL;
}

static const struct node *bare(const struct node *node)
{
    while (node->kind == KIND_PARENTHESES || node->kind == KIND_IMPLICIT_CAST) {
        const struct node *inner = first_operand(node);
        if (inner == NULL) {
            return node;
        }
        node = inner;
    }
    return node;
}

static bool is_ascii_constant(const struct node *node)
{
    const struct node *constant = bare(node);
    bool text = node_is(constant, NODE_TEXT_VALUE);
    bool character = constant->kind == KIND_CHARACTER_LITERAL && !text;
    if (!character && constant->kind != KIND_INTEGER_LITERAL) {
        return false;
    }
    struct literal literal = literal_number(constant->value);
    bool negative = literal.negative && literal.magnitude > 0;
    return literal.known && !literal.huge && !negative && literal.magnitude < 0x80;
}

static bool compares_safely(struct arena *arena, const struct character_use *use)
{
    const struct node *other = NULL;
    size_t count = 0;
    for (size_t i = 0; i < use->parent->inner_count; i++) {
        const struct node *operand = use->parent->inner[i];
        if (node_has_content(operand) && bare(operand) != bare(use->node)) {
            other = operand;
            count++;
        }
    }
    return count == 1 && (is_ascii_constant(other) || is_plain_char(arena, bare(other)));
}

static const char *binary_context(struct arena *arena, const struct character_use *use)
{
    static const char *const arithmetic[] = {"+", "-", "*", "/", "%", "&", "|", "^"};
    static const char *const shifts[] = {"<<", ">>"};
    static const char *const comparisons[] = {"<", ">", "<=", ">="};
    static const char *const equalities[] = {"==", "!="};
    if (is_one_of(use->operator, arithmetic, sizeof arithmetic / sizeof arithmetic[0])) {
        return "arithmetic";
    }
    if (is_one_of(use->operator, shifts, sizeof shifts / sizeof shifts[0])) {
        return "shift";
    }
    if (is_one_of(use->operator, comparisons, sizeof comparisons / sizeof comparisons[0])) {
        return "comparison";
    }
    if (is_one_of(use->operator, equalities, sizeof equalities / sizeof equalities[0])) {
        return compares_safely(arena, use) ? NULL : "comparison";
    }
    return "conversion";
}

static struct text assigned_operator(const struct node *node)
{
    struct text operator = node->operator;
    size_t length = operator.length;
    while (length > 0 && ((unsigned char)operator.bytes[length - 1] & 0xC0) == 0x80) {
        length--;
    }
    return text_slice(operator, 0, length > 0 ? length - 1 : 0);
}

static const char *operand_context(struct arena *arena, const struct node *parent, const struct node *node)
{
    static const char *const signs[] = {"-", "+", "~"};
    if (parent == NULL || parent->kind == KIND_CALL) {
        return parent == NULL ? "conversion" : NULL;
    }
    if (parent->kind == KIND_SUBSCRIPT) {
        return "index";
    }
    if (parent->kind == KIND_BINARY || parent->kind == KIND_COMPOUND_ASSIGN) {
        bool assigned = parent->kind == KIND_COMPOUND_ASSIGN;
        struct character_use use = {parent, node, assigned ? assigned_operator(parent) : parent->operator};
        return binary_context(arena, &use);
    }
    bool negated = parent->kind == KIND_UNARY && node_operator_is(parent, signs, sizeof signs / sizeof signs[0]);
    return negated ? "arithmetic" : "conversion";
}

static bool is_widening(struct arena *arena, const struct node *node)
{
    static const char *const wider[] = {"short", "unsigned short", "int",       "unsigned int",
                                        "long",  "unsigned long",  "long long", "unsigned long long"};
    bool cast = node->kind == KIND_IMPLICIT_CAST || node->kind == KIND_EXPLICIT_CAST;
    const struct node *operand = cast && node->cast == CAST_INTEGER ? first_operand(node) : NULL;
    return operand != NULL && is_plain_char(arena, operand) &&
           is_one_of(unqualified_type(arena, node), wider, sizeof wider / sizeof wider[0]);
}

static bool has_plain_operand(struct arena *arena, const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i]) && is_plain_char(arena, node->inner[i])) {
            return true;
        }
    }
    return false;
}

static const char *direct_context(struct arena *arena, const struct node *node)
{
    static const char *const steps[] = {"++", "--"};
    bool step = node->kind == KIND_UNARY && node_operator_is(node, steps, 2);
    if (node->kind == KIND_SUBSCRIPT) {
        return has_plain_operand(arena, node) ? "index" : NULL;
    }
    const struct node *operand = step || node->kind == KIND_COMPOUND_ASSIGN ? first_operand(node) : NULL;
    if (operand == NULL || !is_plain_char(arena, operand)) {
        return NULL;
    }
    struct character_use use = {node, operand, assigned_operator(node)};
    return step ? "arithmetic" : binary_context(arena, &use);
}

static void push(struct arena *arena, struct list *stack, const struct node *node, const struct node *parent)
{
    struct visit *visit = list_add(arena, stack, sizeof *visit);
    visit->node = node;
    visit->parent = parent;
}

static void scan_node(struct unit_files *files, struct fact_rows *facts, const struct visit *visit)
{
    const char *context = direct_context(facts->arena, visit->node);
    if (context == NULL && is_widening(facts->arena, visit->node)) {
        context = operand_context(facts->arena, visit->parent, visit->node);
    }
    if (context != NULL) {
        struct site site = site_of(files, visit->node);
        add_word_fact(facts, &site, "context", context);
    }
}

struct json_value *plain_char_facts(struct unit_files *files, struct node *body)
{
    struct fact_rows facts = {files->work.arena, {NULL, 0, 0}};
    struct list stack = {NULL, 0, 0};
    push(facts.arena, &stack, body, NULL);
    while (stack.count > 0) {
        const struct visit *visits = stack.items;
        struct visit visit = visits[--stack.count];
        scan_node(files, &facts, &visit);
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            if (node_has_content(visit.node->inner[i])) {
                push(facts.arena, &stack, visit.node->inner[i], visit.node);
            }
        }
    }
    return fact_rows_unique_json(&facts);
}
