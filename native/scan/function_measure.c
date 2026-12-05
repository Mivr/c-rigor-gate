#include "function_measure.h"

#include <string.h>

struct step {
    long long depth;
    bool transparent;
    const struct node *parent;
};

static void walk(struct function_measure *measure, struct node *node, const struct step *step);

static bool is_control(enum node_kind kind)
{
    return kind == KIND_IF || kind == KIND_WHILE || kind == KIND_FOR || kind == KIND_DO || kind == KIND_SWITCH;
}

static bool is_decision(const struct node *node)
{
    static const char *const operators[] = {"&&", "||"};
    static const enum node_kind kinds[] = {KIND_IF,          KIND_WHILE,              KIND_FOR,  KIND_DO,           KIND_CASE,
                                           KIND_CONDITIONAL, KIND_BINARY_CONDITIONAL, KIND_GOTO, KIND_INDIRECT_GOTO};
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if (node->kind == kinds[i]) {
            return true;
        }
    }
    return node->kind == KIND_BINARY && node_operator_is(node, operators, 2);
}

static void reach_depth(struct function_measure *measure, long long depth)
{
    measure->nesting = depth > measure->nesting ? depth : measure->nesting;
}

static void walk_children(struct function_measure *measure, const struct node *node, const struct step *step)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        struct step next = *step;
        next.transparent = step->transparent && node->inner[i] != NULL && node->inner[i]->kind == KIND_COMPOUND;
        walk(measure, node->inner[i], &next);
    }
}

static void walk_block(struct function_measure *measure, const struct node *node, const struct step *step)
{
    struct step next = {step->transparent ? step->depth : step->depth + 1, false, node};
    reach_depth(measure, next.depth);
    for (size_t i = 0; i < node->inner_count; i++) {
        measure->statements += node_has_content(node->inner[i]) ? 1 : 0;
    }
    walk_children(measure, node, &next);
}

static bool is_else_if(const struct node *node, const struct node *parent)
{
    bool nested = node->kind == KIND_IF && parent != NULL && parent->kind == KIND_IF && node_is(parent, NODE_HAS_ELSE);
    return nested && parent->inner_count > 0 && parent->inner[parent->inner_count - 1] == node;
}

static bool is_bare_body(const struct node *node, size_t index)
{
    size_t first = node->kind == KIND_DO ? 0 : node->kind == KIND_FOR ? 4 : 1;
    bool body = index >= first && (node->kind != KIND_DO || index == 0);
    return body && node_has_content(node->inner[index]) && node->inner[index]->kind != KIND_COMPOUND;
}

static void walk_control(struct function_measure *measure, const struct node *node, const struct step *step)
{
    struct step next = {is_else_if(node, step->parent) ? step->depth : step->depth + 1, true, node};
    reach_depth(measure, next.depth);
    for (size_t i = 0; i < node->inner_count; i++) {
        measure->statements += is_bare_body(node, i) ? 1 : 0;
    }
    walk_children(measure, node, &next);
}

static void count_labelled(struct function_measure *measure, const struct node *node)
{
    bool labels = node->kind == KIND_LABEL || node->kind == KIND_CASE || node->kind == KIND_DEFAULT || node->kind == KIND_ATTRIBUTED;
    for (size_t i = 0; labels && i < node->inner_count; i++) {
        const struct node *child = node->inner[i];
        bool statement = node_has_content(child) && !node_is(child, NODE_EXPRESSION_NAME) && child->kind != KIND_COMPOUND;
        measure->statements += statement ? 1 : 0;
    }
}

static void measure_node(struct function_measure *measure, struct node *node)
{
    if (is_decision(node)) {
        measure->cyclomatic++;
    } else if (node->kind == KIND_CALL) {
        measure_call(measure, node);
    } else if (node->kind == KIND_DECLARATION_REFERENCE) {
        measure_reference(measure, node);
    } else if (node->kind == KIND_CLEANUP_ATTRIBUTE) {
        measure_cleanup(measure, node);
    }
}

static void walk(struct function_measure *measure, struct node *node, const struct step *step)
{
    if (!node_has_content(node) || measure->scan->work.failure->raised) {
        return;
    }
    const struct unit_file *file = node->begin.expansion.file;
    conversions_note(&measure->conversions, node);
    measure->foreign = measure->foreign || (node->begin.present && file != NULL && file != measure->home);
    if (node->kind == KIND_COMPOUND) {
        walk_block(measure, node, step);
        return;
    }
    measure_node(measure, node);
    if (is_control(node->kind)) {
        walk_control(measure, node, step);
        return;
    }
    struct step next = {step->depth, false, node};
    count_labelled(measure, node);
    walk_children(measure, node, &next);
}

void function_measure_run(struct function_measure *measure, struct unit_scan *scan, struct node *body)
{
    struct step start = {0, true, NULL};
    memset(measure, 0, sizeof *measure);
    measure->scan = scan;
    conversions_open(&measure->conversions, scan);
    measure->indirect = json_new(scan->work.arena, JSON_ARRAY);
    measure->references = json_new(scan->work.arena, JSON_ARRAY);
    measure->home = body->begin.expansion.file;
    measure->cyclomatic = 1;
    walk(measure, body, &start);
}
