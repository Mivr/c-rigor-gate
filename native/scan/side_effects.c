#include "expression_facts.h"

#include "sites.h"

struct visit {
    const struct node *node;
    const struct node *parent;
    size_t index;
    bool guarded;
};

struct effects {
    size_t count;
    bool guarded;
    struct list nested;
};

static void push(struct arena *arena, struct list *stack, struct visit visit)
{
    struct visit *slot = list_add(arena, stack, sizeof *slot);
    *slot = visit;
}

static struct visit pop(struct list *stack)
{
    const struct visit *visits = stack->items;
    return visits[--stack->count];
}

static bool is_side_effect(const struct node *node)
{
    static const char *const steps[] = {"++", "--"};
    static const char *const assignment[] = {"="};
    return node->kind == KIND_COMPOUND_ASSIGN || (node->kind == KIND_BINARY && node_operator_is(node, assignment, 1)) ||
           (node->kind == KIND_UNARY && node_operator_is(node, steps, 2));
}

static bool guards(const struct node *node)
{
    static const char *const operators[] = {"&&", "||"};
    return node->kind == KIND_CONDITIONAL || node->kind == KIND_BINARY_CONDITIONAL ||
           (node->kind == KIND_BINARY && node_operator_is(node, operators, 2));
}

static void push_parts(struct arena *arena, struct list *stack, const struct visit *visit)
{
    const struct node *node = visit->node;
    bool call = node->kind == KIND_CALL;
    bool guarded = visit->guarded || (!call && guards(node));
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i])) {
            struct visit next = {node->inner[i], NULL, 0, guarded};
            push(arena, stack, next);
            guarded = guarded || call;
        }
    }
}

static void note_nested(struct arena *arena, struct effects *effects, const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i])) {
            struct visit nested = {node->inner[i], NULL, 0, false};
            push(arena, &effects->nested, nested);
        }
    }
}

static struct effects count_effects(struct arena *arena, const struct node *root)
{
    struct effects effects = {0, false, {NULL, 0, 0}};
    struct list stack = {NULL, 0, 0};
    struct visit start = {root, NULL, 0, false};
    push(arena, &stack, start);
    while (stack.count > 0) {
        struct visit visit = pop(&stack);
        if (visit.node->kind == KIND_STATEMENT_EXPRESSION) {
            note_nested(arena, &effects, visit.node);
            continue;
        }
        if (is_side_effect(visit.node)) {
            effects.count++;
            effects.guarded = effects.guarded || visit.guarded;
        }
        push_parts(arena, &stack, &visit);
    }
    return effects;
}

static bool is_condition(const struct visit *visit)
{
    enum node_kind kind = visit->parent == NULL ? KIND_OTHER : visit->parent->kind;
    size_t slot = kind == KIND_FOR ? 2 : kind == KIND_DO ? 1 : 0;
    bool conditional = kind == KIND_FOR || kind == KIND_DO || kind == KIND_IF || kind == KIND_WHILE;
    return conditional && visit->index == slot;
}

static void note_expression(struct unit_files *files, struct fact_rows *facts, struct list *stack, const struct visit *visit)
{
    struct effects effects = count_effects(facts->arena, visit->node);
    const struct visit *nested = effects.nested.items;
    for (size_t i = 0; i < effects.nested.count; i++) {
        push(facts->arena, stack, nested[i]);
    }
    bool conditional = effects.count > 0 && (effects.guarded || is_condition(visit));
    if (effects.count <= 1 && !conditional) {
        return;
    }
    struct site site = site_of(files, visit->node);
    if (effects.count > 1) {
        add_word_fact(facts, &site, "kind", "multiple");
    }
    if (conditional) {
        add_word_fact(facts, &site, "kind", "condition");
    }
}

static void scan_body(struct unit_files *files, struct fact_rows *facts, const struct node *body)
{
    struct list stack = {NULL, 0, 0};
    struct visit start = {body, NULL, 0, false};
    push(facts->arena, &stack, start);
    while (stack.count > 0) {
        struct visit visit = pop(&stack);
        if (!node_has_content(visit.node)) {
            continue;
        }
        if (node_is(visit.node, NODE_EXPRESSION)) {
            note_expression(files, facts, &stack, &visit);
            continue;
        }
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            struct visit next = {visit.node->inner[i], visit.node, i, false};
            push(facts->arena, &stack, next);
        }
    }
}

struct json_value *side_effect_facts(struct unit_files *files, struct node *body)
{
    struct fact_rows facts = {files->work.arena, {NULL, 0, 0}};
    scan_body(files, &facts, body);
    return fact_rows_unique_json(&facts);
}
