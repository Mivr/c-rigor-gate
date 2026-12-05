#include "unit_structure.h"

#include "expression_facts.h"
#include "expressions.h"
#include "function_measure.h"
#include "pytext.h"
#include "sites.h"

struct body_extent {
    long long lines;
    bool macro;
    long long end_line;
};

static long long lines_between(const struct point *begin, const struct point *end)
{
    bool comparable = begin->file != NULL && begin->file == end->file && begin->line != NO_LINE && end->line != NO_LINE;
    return comparable && end->line >= begin->line ? end->line - begin->line + 1 : NO_LINE;
}

static struct body_extent extent_of(struct work work, const struct node *body)
{
    struct body_extent extent = {NO_LINE, body->begin.macro || body->end.macro, NO_LINE};
    if (!body->begin.present || !body->end.present) {
        work_fail_literal(work, "ScanError", "a function body without a plain or macro location");
        return extent;
    }
    if (body->end.expansion.file == NULL) {
        work_fail_literal(work, "TypeError", "'NoneType' object is not subscriptable");
        return extent;
    }
    long long written = lines_between(&body->begin.spelling, &body->end.spelling);
    long long expanded = lines_between(&body->begin.expansion, &body->end.expansion);
    extent.lines = written > expanded ? written : expanded;
    extent.end_line = body->end.expansion.line;
    return extent;
}

static bool is_readable(struct work work, const struct node *function)
{
    if (function->location.present && function->location.expansion.file != NULL && function->location.expansion.line != NO_LINE) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "function ");
    buffer_add_text(&message, function->name.bytes == NULL ? text_of("None") : function->name);
    buffer_add_string(&message, " has no readable location");
    return work_fail(work, "ScanError", &message);
}

static long long parameter_count(const struct node *function)
{
    long long count = text_contains(function->type, "...") ? 1 : 0;
    for (size_t i = 0; i < function->inner_count; i++) {
        count += function->inner[i] != NULL && function->inner[i]->kind == KIND_PARAMETER ? 1 : 0;
    }
    return count;
}

static void put_measures(struct arena *arena, struct json_value *fact, const struct function_measure *measure)
{
    json_put_literal(arena, fact, "nesting", json_integer(arena, measure->nesting));
    json_put_literal(arena, fact, "cyclomatic", json_integer(arena, measure->cyclomatic));
    json_put_literal(arena, fact, "statements", json_integer(arena, measure->statements));
    json_put_literal(arena, fact, "calls", measure_calls_json(measure));
    json_put_literal(arena, fact, "indirect", measure->indirect);
    json_put_literal(arena, fact, "refs", measure->references);
}

static struct json_value *function_fact(struct unit_scan *scan, const struct node *function, struct row_key *key)
{
    struct arena *arena = scan->work.arena;
    struct text linked = function_key(&scan->keys, function);
    bool is_static = function_is_static(&scan->keys, function);
    struct site site = site_of_point(scan->files, &function->location.expansion);
    struct json_value *fact = site_json(arena, &site);
    json_put_literal(arena, fact, "name", json_string(arena, function->name));
    json_put_literal(arena, fact, "key", json_string(arena, linked));
    json_put_literal(arena, fact, "static", json_boolean(arena, is_static));
    json_put_literal(arena, fact, "params", json_integer(arena, parameter_count(function)));
    json_put_literal(arena, fact, "type", c_type_function(&scan->types, node_type(function), false));
    site_key(key, arena, &site);
    row_key_text(key, linked);
    row_key_order_ends(key);
    return fact;
}

static void scan_function(struct unit_scan *scan, const struct node *function, struct fact_rows *facts)
{
    struct arena *arena = scan->work.arena;
    struct node *body = node_body(function);
    struct function_measure *measure = arena_allocate(arena, sizeof *measure);
    struct row_key key;
    if (!is_readable(scan->work, function)) {
        return;
    }
    function_measure_run(measure, scan, body);
    struct body_extent extent = extent_of(scan->work, body);
    extent.lines = measure->foreign ? NO_LINE : extent.lines;
    struct json_value *fact = function_fact(scan, function, &key);
    json_put_literal(arena, fact, "end_line", line_json(arena, extent.end_line));
    json_put_literal(arena, fact, "body_lines", line_json(arena, extent.lines));
    json_put_literal(arena, fact, "split", json_boolean(arena, extent.lines == NO_LINE));
    json_put_literal(arena, fact, "macro", json_boolean(arena, extent.macro));
    put_measures(arena, fact, measure);
    conversions_put(&measure->conversions, fact);
    json_put_literal(arena, fact, "side_effects", side_effect_facts(scan->files, body));
    json_put_literal(arena, fact, "plain_chars", plain_char_facts(scan->files, body));
    fact_rows_add(facts, &key, fact);
}

static void push(struct arena *arena, struct list *stack, struct node *node)
{
    struct node **slot = list_add(arena, stack, sizeof *slot);
    *slot = node;
}

static struct node *pop(struct list *stack)
{
    struct node *const *nodes = stack->items;
    return nodes[--stack->count];
}

static void note_reference(struct unit_scan *scan, struct node *node, struct fact_rows *facts)
{
    struct arena *arena = scan->work.arena;
    struct node *callee = node->kind == KIND_CALL ? node_first_child(node) : NULL;
    struct node *named = callee == NULL ? NULL : peel(callee);
    if (named != NULL && function_reference(named) != NULL) {
        named->flags |= NODE_CALLED;
    }
    const struct node *function = function_reference(node);
    if (function == NULL || node_is(node, NODE_CALLED) || !node->begin.present) {
        return;
    }
    struct row_key key;
    struct site site = site_of_point(scan->files, &node->begin.expansion);
    struct text linked = function_key(&scan->keys, function);
    struct json_value *fact = site_json(arena, &site);
    json_put_literal(arena, fact, "to", json_string(arena, linked));
    json_put_literal(arena, fact, "type", c_type_function(&scan->types, node_type(function), false));
    site_key(&key, arena, &site);
    row_key_text(&key, linked);
    row_key_order_ends(&key);
    fact_rows_add(facts, &key, fact);
}

static struct json_value *outer_references(struct unit_scan *scan, struct list stack)
{
    struct fact_rows facts = {scan->work.arena, {NULL, 0, 0}};
    while (stack.count > 0) {
        struct node *node = pop(&stack);
        if (!node_has_content(node)) {
            continue;
        }
        note_reference(scan, node, &facts);
        for (size_t i = node->inner_count; i > 0; i--) {
            push(scan->work.arena, &stack, node->inner[i - 1]);
        }
    }
    return fact_rows_json(&facts);
}

static void put_outer_conversions(struct unit_scan *scan, struct list stack, struct json_value *facts)
{
    struct conversions conversions;
    conversions_open(&conversions, scan);
    while (stack.count > 0) {
        struct node *node = pop(&stack);
        if (!node_has_content(node)) {
            continue;
        }
        conversions_note(&conversions, node);
        for (size_t i = 0; i < node->inner_count; i++) {
            push(scan->work.arena, &stack, node->inner[i]);
        }
    }
    conversions_put(&conversions, facts);
}

static bool check_count(struct unit_scan *scan, size_t scanned)
{
    size_t held = function_definition_count(&scan->keys);
    struct buffer message;
    if (held == scanned || scan->work.failure->raised) {
        return !scan->work.failure->raised;
    }
    buffer_start(&message, scan->work.arena);
    buffer_add_string(&message, "the tree holds ");
    buffer_add_unsigned(&message, held);
    buffer_add_string(&message, " function definitions, the scan accounted for ");
    buffer_add_unsigned(&message, scanned);
    return work_fail(scan->work, "ScanError", &message);
}

struct top_level {
    struct fact_rows functions;
    struct list rest;
    struct list own;
};

static void sort_top_level(struct unit_scan *scan, struct node *node, struct top_level *top)
{
    const struct node *body = node->kind == KIND_FUNCTION ? node_body(node) : NULL;
    bool foreign = node_is(node, NODE_IMPLICIT) || is_system_spot(&node->location);
    if (body != NULL && !foreign) {
        scan_function(scan, node, &top->functions);
    } else if (body == NULL) {
        push(scan->work.arena, &top->rest, node);
        if (!foreign) {
            push(scan->work.arena, &top->own, node);
        }
    }
}

bool scan_functions(struct unit_scan *scan, struct json_value *facts)
{
    struct arena *arena = scan->work.arena;
    struct top_level top = {{arena, {NULL, 0, 0}}, {NULL, 0, 0}, {NULL, 0, 0}};
    const struct node *root = scan->ast.root;
    for (size_t i = 0; i < root->inner_count && !scan->work.failure->raised; i++) {
        if (root->inner[i] != NULL) {
            sort_top_level(scan, root->inner[i], &top);
        }
    }
    if (!check_count(scan, top.functions.rows.count)) {
        return false;
    }
    json_put_literal(arena, facts, "functions", fact_rows_json(&top.functions));
    json_put_literal(arena, facts, "refs", outer_references(scan, top.rest));
    put_outer_conversions(scan, top.own, facts);
    return !scan->work.failure->raised;
}
