#include "function_measure.h"

#include "callee_source.h"
#include "expressions.h"
#include "sites.h"
#include "text_set.h"

struct call {
    struct text callee;
    bool passes_function;
    long long line;
    struct text library;
    struct list passed;
    bool opaque;
};

struct call_site {
    struct text callee;
    bool passes_function;
    long long line;
};

static struct call *find_call(struct function_measure *measure, const struct call_site *site)
{
    struct arena *arena = measure->scan->work.arena;
    unsigned name = names_add(measure->scan->files->names, site->callee);
    unsigned key = name * 2 + (site->passes_function ? 1 : 0);
    if (id_map_add(arena, &measure->call_index, key, (unsigned)measure->calls.count)) {
        struct call *fresh = list_add(arena, &measure->calls, sizeof *fresh);
        fresh->callee = site->callee;
        fresh->passes_function = site->passes_function;
        fresh->line = site->line;
    }
    struct call *calls = measure->calls.items;
    return &calls[*id_map_value(&measure->call_index, key)];
}

static void push(struct arena *arena, struct list *stack, const struct node *node)
{
    const struct node **slot = list_add(arena, stack, sizeof *slot);
    *slot = node;
}

static void push_handed_over(struct arena *arena, struct list *stack, const struct node *node)
{
    struct node *callee = node->kind == KIND_CALL ? node_first_child(node) : NULL;
    bool named_call = callee != NULL && function_reference(peel(callee)) != NULL;
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL && !(named_call && node->inner[i] == callee)) {
            push(arena, stack, node->inner[i]);
        }
    }
}

static void note_named_functions(struct unit_scan *scan, const struct node *argument, struct list *passed)
{
    struct list stack = {NULL, 0, 0};
    push(scan->work.arena, &stack, argument);
    while (stack.count > 0) {
        const struct node *const *nodes = stack.items;
        const struct node *node = nodes[--stack.count];
        const struct node *function = function_reference(node);
        if (function != NULL) {
            list_add_text(scan->work.arena, passed, function_key(&scan->keys, function));
        }
        push_handed_over(scan->work.arena, &stack, node);
    }
}

static void note_vendor_call(struct function_measure *measure, struct call *call, const struct node *node)
{
    const struct node *callee = node_first_child(node);
    for (size_t i = 0; i < node->inner_count; i++) {
        struct node *argument = node->inner[i];
        if (argument == NULL || argument == callee) {
            continue;
        }
        note_named_functions(measure->scan, argument, &call->passed);
        bool unnamed = is_pointer_typed(argument) && !is_null_constant(argument) && function_reference(peel(argument)) == NULL;
        call->opaque = call->opaque || unnamed;
    }
}

static bool passes_function(const struct node *node)
{
    const struct node *callee = node_first_child(node);
    for (size_t i = 0; i < node->inner_count; i++) {
        struct node *argument = node->inner[i];
        bool is_argument = argument != NULL && argument != callee;
        if (is_argument && (function_reference(peel(argument)) != NULL || is_pointer_typed(argument))) {
            return true;
        }
    }
    return false;
}

static void note_indirect_call(struct function_measure *measure, const struct node *node, struct node *callee)
{
    struct unit_scan *scan = measure->scan;
    struct site site = site_of(scan->files, node);
    struct json_value *fact = site_json(scan->work.arena, &site);
    json_put_literal(scan->work.arena, fact, "type", c_type_function(&scan->types, node_type(callee), true));
    json_put_literal(scan->work.arena, fact, "source", callee_source(scan, callee));
    json_append(scan->work.arena, measure->indirect, fact);
}

static void note_direct_call(struct function_measure *measure, struct node *node, const struct node *function)
{
    struct unit_scan *scan = measure->scan;
    struct text key = function_key(&scan->keys, function);
    struct call_site site = {key, passes_function(node), site_of(scan->files, node).line};
    struct call *call = find_call(measure, &site);
    call->line = site.line < call->line ? site.line : call->line;
    struct text library = function_vendor_library(&scan->keys, function);
    if (library.length > 0) {
        call->library = library;
        note_vendor_call(measure, call, node);
    }
}

void measure_call(struct function_measure *measure, struct node *node)
{
    struct node *callee = node_first_child(node);
    if (callee == NULL) {
        work_fail_literal(measure->scan->work, "ScanError", "a call without a callee");
        return;
    }
    struct node *named = peel(callee);
    const struct node *function = function_reference(named);
    if (function == NULL) {
        note_indirect_call(measure, node, callee);
        return;
    }
    named->flags |= NODE_CALLED;
    note_direct_call(measure, node, function);
}

void measure_cleanup(struct function_measure *measure, const struct node *node)
{
    const struct node *function = node->cleanup;
    if (function != NULL && function->kind == KIND_FUNCTION) {
        bool placed = node->begin.present && node->begin.expansion.file != NULL;
        struct call_site site = {function_key(&measure->scan->keys, function), false, placed ? node->begin.expansion.line : 0};
        find_call(measure, &site);
    }
}

void measure_reference(struct function_measure *measure, const struct node *node)
{
    struct unit_scan *scan = measure->scan;
    const struct node *function = function_reference(node);
    if (function == NULL || node_is(node, NODE_CALLED)) {
        return;
    }
    struct site site = site_of(scan->files, node);
    struct json_value *fact = site_json(scan->work.arena, &site);
    json_put_literal(scan->work.arena, fact, "to", json_string(scan->work.arena, function_key(&scan->keys, function)));
    json_put_literal(scan->work.arena, fact, "type", c_type_function(&scan->types, node_type(function), false));
    json_append(scan->work.arena, measure->references, fact);
}

static struct json_value *passed_json(struct arena *arena, const struct call *call)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    struct text_set passed;
    text_set_build(arena, call->passed.items, call->passed.count, &passed);
    for (size_t i = 0; i < passed.count; i++) {
        json_append(arena, array, json_string(arena, passed.items[i]));
    }
    return array;
}

static struct json_value *call_json(struct arena *arena, const struct call *call)
{
    struct json_value *fact = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, fact, "to", json_string(arena, call->callee));
    json_put_literal(arena, fact, "fp_args", json_boolean(arena, call->passes_function));
    json_put_literal(arena, fact, "line", line_json(arena, call->line));
    if (call->library.length > 0) {
        json_put_literal(arena, fact, "lib", json_string(arena, call->library));
        json_put_literal(arena, fact, "passes", passed_json(arena, call));
        json_put_literal(arena, fact, "opaque", json_boolean(arena, call->opaque));
    }
    return fact;
}

struct json_value *measure_calls_json(const struct function_measure *measure)
{
    struct arena *arena = measure->scan->work.arena;
    struct fact_rows facts = {arena, {NULL, 0, 0}};
    const struct call *calls = measure->calls.items;
    for (size_t i = 0; i < measure->calls.count; i++) {
        struct row_key key;
        row_key_start(&key, arena);
        row_key_text(&key, calls[i].callee);
        row_key_line(&key, calls[i].passes_function ? 1 : 0);
        row_key_order_ends(&key);
        fact_rows_add(&facts, &key, call_json(arena, &calls[i]));
    }
    return fact_rows_json(&facts);
}
