#include "magic_literals.h"

#include "fact_rows.h"
#include "macro_numbers.h"
#include "pytext.h"
#include "sites.h"

enum literal_place { PLACE_FREE, PLACE_ALLOWED, PLACE_CONSTANT };

struct literal_visit {
    const struct node *node;
    enum literal_place place;
};

struct literal_scan {
    struct unit_files *files;
    const struct text_set *paths;
    struct fact_rows facts;
    struct list stack;
    struct macro_table macros;
};

static void push(struct literal_scan *scan, const struct node *node, enum literal_place place)
{
    struct literal_visit *visit = list_add(scan->facts.arena, &scan->stack, sizeof *visit);
    visit->node = node;
    visit->place = place;
}

static struct text trimmed(struct text type)
{
    while (type.length > 0 && type.bytes[type.length - 1] == ' ') {
        type.length--;
    }
    return type;
}

static struct text without_bounds(struct text type)
{
    struct text object = trimmed(type);
    while (object.length > 0 && object.bytes[object.length - 1] == ']') {
        size_t open = object.length;
        while (open > 0 && object.bytes[open - 1] != '[') {
            open--;
        }
        object = trimmed((struct text){object.bytes, open > 0 ? open - 1 : 0});
    }
    return object;
}

static bool is_const_type(struct text type)
{
    struct text object = without_bounds(type);
    if (object.length == 0 || text_contains(object, "(")) {
        return false;
    }
    if (text_contains(object, "*")) {
        return text_ends_with(object, text_of("*const")) || text_ends_with(object, text_of("* const"));
    }
    return text_starts_with(object, text_of("const ")) || text_ends_with(object, text_of(" const"));
}

static bool opens_allowed(const struct node *node)
{
    bool declared = node->kind == KIND_ENUMERATOR || node->kind == KIND_STATIC_ASSERT || node->kind == KIND_FIELD;
    return declared || node_is(node, NODE_ATTRIBUTE);
}

static bool is_constant(const struct node *node)
{
    return node->kind == KIND_VARIABLE && (is_const_type(node->type) || is_const_type(node->desugared_type));
}

static bool is_literal(const struct node *node)
{
    return node->kind == KIND_INTEGER_LITERAL || node->kind == KIND_FLOATING_LITERAL;
}

static bool is_wrapper(const struct node *node)
{
    static const char *const minus[] = {"-"};
    bool cast = node->kind == KIND_IMPLICIT_CAST || node->kind == KIND_EXPLICIT_CAST || node->kind == KIND_PARENTHESES;
    return (cast || (node->kind == KIND_UNARY && node_operator_is(node, minus, 1))) && node_only_child(node) != NULL;
}

static bool is_named_value(const struct node *node)
{
    const struct node *value = node;
    while (is_wrapper(value)) {
        value = node_only_child(value);
    }
    return is_literal(value);
}

static enum literal_place place_of_child(enum literal_place place, const struct node *child)
{
    if (place == PLACE_ALLOWED || opens_allowed(child)) {
        return PLACE_ALLOWED;
    }
    if (place != PLACE_CONSTANT) {
        return PLACE_FREE;
    }
    if (child->kind == KIND_INIT_LIST) {
        return PLACE_CONSTANT;
    }
    return is_named_value(child) ? PLACE_ALLOWED : PLACE_FREE;
}

static enum literal_place place_inside(const struct literal_visit *visit)
{
    if (visit->place == PLACE_ALLOWED || opens_allowed(visit->node)) {
        return PLACE_ALLOWED;
    }
    return is_constant(visit->node) ? PLACE_CONSTANT : visit->place;
}

static const struct point *reported_point(struct literal_scan *scan, const struct node *node)
{
    const struct spot *begin = &node->begin;
    if (point_in_product(&begin->spelling)) {
        return &begin->spelling;
    }
    if (begin->spelling.file == NULL || !begin->spelling.file->compiler) {
        return NULL;
    }
    if (!scan->macros.built) {
        macro_table_build(scan->files, scan->paths, &scan->macros);
    }
    return macro_makes_number(scan->files, &scan->macros, &begin->expansion) ? &begin->expansion : NULL;
}

static void add_literal(struct literal_scan *scan, const struct node *node, const struct point *point)
{
    struct fact_rows *facts = &scan->facts;
    struct site site = site_of_point(scan->files, point);
    struct row_key key;
    struct json_value *fact = site_json(facts->arena, &site);
    json_put_literal(facts->arena, fact, "value", json_string(facts->arena, node->value));
    site_key(&key, facts->arena, &site);
    row_key_text(&key, node->value);
    row_key_order_ends(&key);
    fact_rows_add(facts, &key, fact);
}

static void visit_literal(struct literal_scan *scan, const struct literal_visit *visit)
{
    const struct node *node = visit->node;
    bool plain = text_is(node->value, "0") || text_is(node->value, "1");
    if (!is_literal(node) || visit->place == PLACE_ALLOWED || plain || !node->begin.present) {
        return;
    }
    const struct point *point = reported_point(scan, node);
    if (point != NULL) {
        add_literal(scan, node, point);
    }
}

struct json_value *magic_literal_facts(struct unit_files *files, const struct node *root, const struct text_set *paths)
{
    struct literal_scan scan = {files, paths, {files->work.arena, {NULL, 0, 0}}, {NULL, 0, 0}, {false, {{NULL, 0, 0}, NULL, 0}, {NULL, 0, 0}}};
    push(&scan, root, PLACE_FREE);
    while (scan.stack.count > 0) {
        const struct literal_visit *visits = scan.stack.items;
        struct literal_visit visit = visits[--scan.stack.count];
        visit_literal(&scan, &visit);
        enum literal_place inside = place_inside(&visit);
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            if (visit.node->inner[i] != NULL) {
                push(&scan, visit.node->inner[i], place_of_child(inside, visit.node->inner[i]));
            }
        }
    }
    return fact_rows_unique_json(&scan.facts);
}
