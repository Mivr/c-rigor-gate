#include "callee_source.h"

#include "expressions.h"
#include "pytext.h"
#include "text_set.h"

struct slot_walk {
    struct unit_scan *scan;
    struct list slots;
};

static void add_slot(struct slot_walk *walk, struct text owner, char separator, struct text name)
{
    struct buffer slot;
    buffer_start(&slot, walk->scan->work.arena);
    buffer_add_text(&slot, owner);
    buffer_add_byte(&slot, separator);
    buffer_add_text(&slot, name);
    list_add_text(walk->scan->work.arena, &walk->slots, buffer_text(&slot));
}

static bool is_own(const struct node *node)
{
    return node != NULL && !node_is(node, NODE_IMPLICIT) && !is_system_spot(&node->location) && node->name.length > 0;
}

static bool is_product_record(const struct node *record)
{
    const struct unit_file *file = record->location.spelling.file;
    bool product = file != NULL && !file->gate && !file->system && file->vendor_library.length == 0;
    return product && !node_is(record, NODE_IMPLICIT) && !is_system_spot(&record->location);
}

static struct text pointed_name(struct text type)
{
    const char *const ends[] = {" *", " *const"};
    for (size_t i = 0; i < sizeof ends / sizeof ends[0]; i++) {
        if (text_ends_with(type, text_of(ends[i]))) {
            struct text base = text_slice(type, 0, type.length - text_of(ends[i]).length);
            return text_starts_with(base, text_of("const ")) ? text_from(base, text_of("const ").length) : base;
        }
    }
    return text_of("");
}

static bool names_function_type(const struct node *root, struct text name)
{
    for (size_t i = 0; name.length > 0 && i < root->inner_count; i++) {
        const struct node *child = root->inner[i];
        bool function = child != NULL && text_contains(child->type, "(") && !text_contains(child->type, "(*");
        if (function && child->kind == KIND_TYPEDEF && text_equal(child->name, name)) {
            return true;
        }
    }
    return false;
}

static bool is_callable(const struct slot_walk *walk, const struct node *node)
{
    return is_pointer_typed(node) || names_function_type(walk->scan->ast.root, pointed_name(node->type));
}

static bool is_slot_field(const struct slot_walk *walk, const struct node *child)
{
    return child != NULL && child->kind == KIND_FIELD && child->name.length > 0 && is_callable(walk, child);
}

static void record_slots(struct slot_walk *walk, const struct node *record, struct text owner)
{
    bool owned = owner.length > 0 && is_product_record(record);
    size_t fields = 0;
    bool all_const = true;
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *child = record->inner[i];
        if (child != NULL && child->kind == KIND_RECORD) {
            record_slots(walk, child, child->name);
        }
        if (owned && is_slot_field(walk, child)) {
            add_slot(walk, owner, '.', child->name);
            fields++;
            all_const = all_const && callee_type_is_const(child);
        }
    }
    if (fields > 0 && all_const) {
        add_slot(walk, owner, '.', text_of("*"));
    }
}

static struct text record_word(struct text type)
{
    const char *const words[] = {"struct ", "union "};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (text_starts_with(type, text_of(words[i]))) {
            return text_from(type, text_of(words[i]).length);
        }
    }
    return text_of("");
}

static const struct node *named_record(const struct node *root, struct text tag)
{
    for (size_t i = 0; tag.length > 0 && i < root->inner_count; i++) {
        const struct node *child = root->inner[i];
        if (child != NULL && child->kind == KIND_RECORD && text_equal(child->name, tag) && child->inner_count > 0) {
            return child;
        }
    }
    return NULL;
}

static const struct node *typedef_record(const struct node *root, const struct node *typedef_node, const struct node *previous)
{
    struct text tag = record_word(typedef_node->type);
    const struct node *record = named_record(root, tag);
    bool unnamed = previous != NULL && previous->name.length == 0;
    bool spelled = text_equal(tag, typedef_node->name) || text_starts_with(tag, text_of("(unnamed "));
    spelled = spelled || text_starts_with(tag, text_of("(anonymous "));
    return record != NULL ? record : unnamed && spelled ? previous : NULL;
}

static void function_slots(struct slot_walk *walk, const struct node *function)
{
    if (node_body(function) == NULL) {
        return;
    }
    for (size_t i = 0; i < function->inner_count; i++) {
        const struct node *child = function->inner[i];
        if (child != NULL && child->kind == KIND_PARAMETER && is_callable(walk, child) && child->name.length > 0) {
            add_slot(walk, function->name, ':', child->name);
        }
    }
}

static struct json_value *slots_json(struct slot_walk *walk)
{
    struct arena *arena = walk->scan->work.arena;
    struct text_set unique;
    text_set_build(arena, walk->slots.items, walk->slots.count, &unique);
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < unique.count; i++) {
        json_append(arena, list, json_string(arena, unique.items[i]));
    }
    return list;
}

static void child_slots(struct slot_walk *walk, const struct node *root, const struct node *child, const struct node *previous)
{
    const struct node *aliased = child->kind == KIND_TYPEDEF ? typedef_record(root, child, previous) : NULL;
    if (child->kind == KIND_RECORD) {
        record_slots(walk, child, child->name);
    }
    if (aliased != NULL) {
        record_slots(walk, aliased, child->name);
    }
    if (is_own(child) && child->kind == KIND_FUNCTION) {
        function_slots(walk, child);
    }
}

struct json_value *callback_slots(struct unit_scan *scan)
{
    struct slot_walk walk = {scan, {NULL, 0, 0}};
    const struct node *root = scan->ast.root;
    const struct node *previous = NULL;
    for (size_t i = 0; root != NULL && i < root->inner_count; i++) {
        const struct node *child = root->inner[i];
        if (child != NULL) {
            child_slots(&walk, root, child, previous);
        }
        previous = child != NULL && child->kind == KIND_RECORD ? child : NULL;
    }
    return slots_json(&walk);
}
