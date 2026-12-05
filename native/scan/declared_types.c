#include "declarations.h"

#include "pytext.h"
#include "sites.h"

struct type_row {
    struct text name;
    const char *where;
    struct text type;
};

struct type_rows {
    struct unit_files *files;
    struct fact_rows facts;
    struct list stack;
    struct site site;
};

struct scope_visit {
    const struct node *node;
    enum name_scope scope;
};

static void add_row(struct type_rows *rows, const struct type_row *row)
{
    struct arena *arena = rows->facts.arena;
    struct json_value *fact = site_json(arena, &rows->site);
    struct row_key key;
    json_put_literal(arena, fact, "name", json_string(arena, row->name));
    json_put_literal(arena, fact, "where", json_literal(arena, row->where));
    json_put_literal(arena, fact, "type", json_string(arena, row->type));
    site_key(&key, arena, &rows->site);
    row_key_text(&key, row->name);
    row_key_text(&key, text_of(row->where));
    row_key_order_ends(&key);
    row_key_text(&key, row->type);
    fact_rows_add(&rows->facts, &key, fact);
}

static struct text return_type(struct text type)
{
    size_t opening = text_find(type, text_of("("), 0);
    struct text after = pytext_strip(text_from(type, opening < type.length ? opening + 1 : opening));
    bool pointer = after.length > 0 && after.bytes[0] == '*';
    return pointer ? text_of("") : pytext_strip(text_slice(type, 0, opening));
}

static struct text parameter_name(struct arena *arena, struct text function, size_t number)
{
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_text(&name, function);
    buffer_add_string(&name, "#param");
    buffer_add_unsigned(&name, number);
    return buffer_text(&name);
}

static void add_function(struct type_rows *rows, const struct node *function)
{
    struct type_row row = {function->name, "return", return_type(function->type)};
    size_t number = 0;
    if (row.type.length > 0) {
        add_row(rows, &row);
    }
    for (size_t i = 0; i < function->inner_count; i++) {
        const struct node *child = function->inner[i];
        if (child != NULL && child->kind == KIND_PARAMETER && child->type.length > 0) {
            struct type_row parameter = {parameter_name(rows->facts.arena, function->name, ++number), "param", child->type};
            add_row(rows, &parameter);
        }
    }
}

static void add_declaration(struct type_rows *rows, const struct declared_child *child)
{
    const struct node *node = child->node;
    struct type_row row = {node->name, NULL, node->type};
    if (node->type.bytes == NULL) {
        return;
    }
    if (node->kind == KIND_FIELD) {
        row.where = "member";
    } else if (node->kind == KIND_TYPEDEF) {
        row.where = "typedef";
    } else if (node->kind == KIND_VARIABLE && child->scope == SCOPE_FILE) {
        row.where = "object";
    }
    if (row.where != NULL) {
        add_row(rows, &row);
    } else if (node->kind == KIND_FUNCTION && child->scope == SCOPE_FILE && !node_is(node, NODE_STATIC)) {
        add_function(rows, node);
    }
}

static bool is_product_place(const struct node *node)
{
    const struct point *place = &node->location.expansion;
    bool placed = node->location.present && place->file != NULL && place->line != NO_LINE;
    return placed && !place->file->system && !place->file->gate;
}

static void visit_child(struct type_rows *rows, const struct scope_visit *parent, const struct node *node)
{
    if (node == NULL) {
        return;
    }
    struct declared_child child = {node, declared_scope(parent->node, node, parent->scope)};
    struct scope_visit *next = list_add(rows->facts.arena, &rows->stack, sizeof *next);
    next->node = node;
    next->scope = child.scope;
    if (node_is(node, NODE_IMPLICIT) || node->kind == KIND_PARAMETER || !is_product_place(node)) {
        return;
    }
    rows->site = site_of_point(rows->files, &node->location.expansion);
    if (node->name.length > 0 || node->kind == KIND_FIELD) {
        add_declaration(rows, &child);
    }
}

struct json_value *declared_types(struct unit_files *files, const struct node *root)
{
    struct type_rows rows = {files, {files->work.arena, {NULL, 0, 0}}, {NULL, 0, 0}, {{NULL, 0}, 0}};
    struct scope_visit *start = list_add(rows.facts.arena, &rows.stack, sizeof *start);
    start->node = root;
    start->scope = SCOPE_FILE;
    while (rows.stack.count > 0) {
        const struct scope_visit *visits = rows.stack.items;
        struct scope_visit visit = visits[--rows.stack.count];
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            visit_child(&rows, &visit, visit.node->inner[i]);
        }
    }
    return fact_rows_unique_json(&rows.facts);
}
