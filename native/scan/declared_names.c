#include "declarations.h"

#include "sites.h"

static const char *const scope_names[] = {"file", "block", "member"};

struct scope_visit {
    const struct node *node;
    enum name_scope scope;
};

enum name_scope declared_scope(const struct node *parent, const struct node *child, enum name_scope scope)
{
    if (parent->kind == KIND_TRANSLATION_UNIT) {
        return SCOPE_FILE;
    }
    if (parent->kind == KIND_RECORD) {
        return child->kind == KIND_FIELD ? SCOPE_MEMBER : scope;
    }
    return parent->kind == KIND_ENUM ? scope : SCOPE_BLOCK;
}

const char *declared_linkage(const struct declared_child *child)
{
    bool variable = child->node->kind == KIND_VARIABLE;
    if (!variable && child->node->kind != KIND_FUNCTION) {
        return "none";
    }
    if (child->scope == SCOPE_FILE) {
        return node_is(child->node, NODE_STATIC) ? "internal" : "external";
    }
    return variable && node_is(child->node, NODE_EXTERN) ? "external" : "none";
}

static const char *name_kind(const struct node *node)
{
    switch (node->kind) {
    case KIND_FUNCTION:
        return "function";
    case KIND_VARIABLE:
    case KIND_PARAMETER:
        return "object";
    case KIND_TYPEDEF:
        return "type";
    case KIND_RECORD:
    case KIND_ENUM:
        return "tag";
    case KIND_ENUMERATOR:
        return "enumerator";
    case KIND_FIELD:
        return "member";
    default:
        return NULL;
    }
}

bool declared_definition(const struct node *node)
{
    if (node->kind == KIND_FUNCTION) {
        return node_body(node) != NULL;
    }
    return node->kind != KIND_VARIABLE || !node_is(node, NODE_EXTERN) || node_is(node, NODE_HAS_INITIALIZER);
}

static void put_name(struct arena *arena, struct json_value *fact, const struct declared_child *child)
{
    json_put_literal(arena, fact, "name", json_string(arena, child->node->name));
    json_put_literal(arena, fact, "kind", json_literal(arena, name_kind(child->node)));
    json_put_literal(arena, fact, "scope", json_literal(arena, scope_names[child->scope]));
    json_put_literal(arena, fact, "linkage", json_literal(arena, declared_linkage(child)));
    json_put_literal(arena, fact, "defined", json_boolean(arena, declared_definition(child->node)));
}

static void add_name(struct unit_files *files, struct fact_rows *facts, const struct declared_child *child)
{
    const struct node *node = child->node;
    struct site site = site_of_point(files, &node->location.expansion);
    struct json_value *fact = site_json(facts->arena, &site);
    struct row_key key;
    put_name(facts->arena, fact, child);
    site_key(&key, facts->arena, &site);
    row_key_text(&key, node->name);
    row_key_text(&key, text_of(name_kind(node)));
    row_key_order_ends(&key);
    row_key_text(&key, text_of(scope_names[child->scope]));
    row_key_text(&key, text_of(declared_linkage(child)));
    row_key_line(&key, declared_definition(node) ? 1 : 0);
    fact_rows_add(facts, &key, fact);
}

static bool is_own_name(const struct node *node)
{
    const struct point *place = &node->location.expansion;
    bool placed = node->location.present && place->file != NULL && place->line != NO_LINE && !place->file->system;
    return placed && name_kind(node) != NULL && node->name.length > 0 && !node_is(node, NODE_IMPLICIT);
}

static void add_own_name(struct unit_files *files, struct fact_rows *facts, const struct declared_child *child)
{
    if (is_own_name(child->node)) {
        add_name(files, facts, child);
    }
}

static void push(struct arena *arena, struct list *stack, struct scope_visit visit)
{
    struct scope_visit *slot = list_add(arena, stack, sizeof *slot);
    *slot = visit;
}

struct json_value *declared_names(struct unit_files *files, const struct node *root)
{
    struct fact_rows facts = {files->work.arena, {NULL, 0, 0}};
    struct list stack = {NULL, 0, 0};
    struct scope_visit start = {root, SCOPE_FILE};
    push(facts.arena, &stack, start);
    while (stack.count > 0) {
        const struct scope_visit *visits = stack.items;
        struct scope_visit visit = visits[--stack.count];
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            if (visit.node->inner[i] == NULL) {
                continue;
            }
            struct declared_child child = {visit.node->inner[i], declared_scope(visit.node, visit.node->inner[i], visit.scope)};
            struct scope_visit next = {child.node, child.scope};
            push(facts.arena, &stack, next);
            add_own_name(files, &facts, &child);
        }
    }
    return fact_rows_unique_json(&facts);
}
