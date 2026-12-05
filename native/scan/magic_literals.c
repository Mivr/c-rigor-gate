#include "magic_literals.h"

#include "fact_rows.h"
#include "pytext.h"
#include "sites.h"

struct literal_visit {
    const struct node *node;
    bool allowed;
};

static void push(struct arena *arena, struct list *stack, const struct node *node, bool allowed)
{
    struct literal_visit *visit = list_add(arena, stack, sizeof *visit);
    visit->node = node;
    visit->allowed = allowed;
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
    bool constant = node->kind == KIND_VARIABLE && (is_const_type(node->type) || is_const_type(node->desugared_type));
    bool declared = node->kind == KIND_ENUMERATOR || node->kind == KIND_STATIC_ASSERT || node->kind == KIND_FIELD;
    return constant || declared || node_is(node, NODE_ATTRIBUTE);
}

static bool is_product_point(const struct point *point)
{
    const struct unit_file *file = point->file;
    return file != NULL && !file->gate && !file->system && file->vendor_library.length == 0;
}

static bool is_magic(const struct literal_visit *visit)
{
    const struct node *node = visit->node;
    bool literal = node->kind == KIND_INTEGER_LITERAL || node->kind == KIND_FLOATING_LITERAL;
    bool plain = text_is(node->value, "0") || text_is(node->value, "1");
    return literal && !visit->allowed && !plain && node->begin.present && is_product_point(&node->begin.spelling);
}

static void add_literal(struct unit_files *files, struct fact_rows *facts, const struct node *node)
{
    struct site site = site_of_point(files, &node->begin.spelling);
    struct row_key key;
    struct json_value *fact = site_json(facts->arena, &site);
    json_put_literal(facts->arena, fact, "value", json_string(facts->arena, node->value));
    site_key(&key, facts->arena, &site);
    row_key_text(&key, node->value);
    row_key_order_ends(&key);
    fact_rows_add(facts, &key, fact);
}

struct json_value *magic_literal_facts(struct unit_files *files, const struct node *root)
{
    struct fact_rows facts = {files->work.arena, {NULL, 0, 0}};
    struct list stack = {NULL, 0, 0};
    push(facts.arena, &stack, root, false);
    while (stack.count > 0) {
        const struct literal_visit *visits = stack.items;
        struct literal_visit visit = visits[--stack.count];
        if (is_magic(&visit)) {
            add_literal(files, &facts, visit.node);
        }
        bool allowed = visit.allowed || opens_allowed(visit.node);
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            if (visit.node->inner[i] != NULL) {
                push(facts.arena, &stack, visit.node->inner[i], allowed);
            }
        }
    }
    return fact_rows_unique_json(&facts);
}
