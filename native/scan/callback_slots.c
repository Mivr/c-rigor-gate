#include "callee_source.h"

#include "expressions.h"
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

static void record_slots(struct slot_walk *walk, const struct node *record)
{
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *child = record->inner[i];
        if (child != NULL && child->kind == KIND_RECORD) {
            record_slots(walk, child);
        }
        if (child != NULL && child->kind == KIND_FIELD && is_pointer_typed(child) && is_own(record) && child->name.length > 0) {
            add_slot(walk, record->name, '.', child->name);
        }
    }
}

static void function_slots(struct slot_walk *walk, const struct node *function)
{
    if (node_body(function) == NULL) {
        return;
    }
    for (size_t i = 0; i < function->inner_count; i++) {
        const struct node *child = function->inner[i];
        if (child != NULL && child->kind == KIND_PARAMETER && is_pointer_typed(child) && child->name.length > 0) {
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

struct json_value *callback_slots(struct unit_scan *scan)
{
    struct slot_walk walk = {scan, {NULL, 0, 0}};
    const struct node *root = scan->ast.root;
    for (size_t i = 0; root != NULL && i < root->inner_count; i++) {
        const struct node *child = root->inner[i];
        if (child != NULL && child->kind == KIND_RECORD) {
            record_slots(&walk, child);
        }
        if (is_own(child) && child->kind == KIND_FUNCTION) {
            function_slots(&walk, child);
        }
    }
    return slots_json(&walk);
}
