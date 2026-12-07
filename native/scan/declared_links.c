#include "unit_structure.h"

#include "buffer.h"
#include "declarations.h"
#include "linked_types.h"
#include "pytext.h"
#include "sites.h"

#include <string.h>

struct link_visit {
    const struct node *node;
    enum name_scope scope;
};

struct link_row {
    struct text name;
    const char *kind;
    bool defined;
    struct text type;
};

static bool is_placed(const struct node *node)
{
    const struct point *place = &node->location.expansion;
    return node->location.present && place->file != NULL && place->line != NO_LINE && !place->file->system && !place->file->gate;
}

static bool is_linked(const struct declared_child *child)
{
    const struct node *node = child->node;
    bool named = node->name.length > 0 && !node_is(node, NODE_IMPLICIT) && (node->kind == KIND_FUNCTION || node->kind == KIND_VARIABLE);
    return is_placed(node) && named && strcmp(declared_linkage(child), "external") == 0;
}

static bool is_record(const struct declared_child *child)
{
    const struct node *node = child->node;
    bool tagged = node_is(node, NODE_STRUCT) || node_is(node, NODE_UNION);
    bool complete = node->kind == KIND_RECORD && node_is(node, NODE_COMPLETE) && tagged;
    return complete && child->scope != SCOPE_BLOCK && is_placed(node);
}

static struct text canonical_type(struct linked_types *types, const struct node *node)
{
    return linked_type_text(types, node_type(node));
}

struct pending_record {
    const struct node *node;
    struct link_row row;
    bool reached;
};

struct link_walk {
    struct unit_scan *scan;
    struct linked_types types;
    struct fact_rows facts;
    struct list stack;
    struct list records;
    struct list reached;
};

static bool defines(const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        const struct node *child = node->inner[i];
        if (child != NULL && child->kind == KIND_ALIAS_ATTRIBUTE && node_is(child, NODE_HAS_ALIAS)) {
            return true;
        }
    }
    return declared_definition(node);
}

static void add_row(struct link_walk *walk, const struct node *node, const struct link_row *row)
{
    struct arena *arena = walk->facts.arena;
    struct site site = site_of_point(walk->scan->files, &node->location.expansion);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "name", json_string(arena, row->name));
    json_put_literal(arena, fact, "kind", json_literal(arena, row->kind));
    json_put_literal(arena, fact, "defined", json_boolean(arena, row->defined));
    json_put_literal(arena, fact, "type", row->type.length > 0 ? json_string(arena, row->type) : json_new(arena, JSON_NULL));
    site_key(&key, arena, &site);
    row_key_text(&key, row->name);
    row_key_order_ends(&key);
    row_key_text(&key, row->type);
    fact_rows_add(&walk->facts, &key, fact);
}

static void add_link(struct link_walk *walk, const struct node *node)
{
    struct link_row row = {node->name, node->kind == KIND_FUNCTION ? "function" : "object", defines(node), canonical_type(&walk->types, node)};
    add_row(walk, node, &row);
    list_add_text(walk->facts.arena, &walk->reached, row.type);
}

static bool names_record(const struct node *node, struct text keyword)
{
    struct text type = node->type;
    if (type.length != keyword.length + node->name.length || !text_starts_with(type, keyword)) {
        return false;
    }
    return memcmp(type.bytes + keyword.length, node->name.bytes, node->name.length) == 0;
}

static struct text record_name(const struct node *parent, size_t index)
{
    const struct node *record = parent->inner[index];
    struct text keyword = text_of(node_is(record, NODE_UNION) ? "union " : "struct ");
    for (size_t i = index + 1; record->name.length == 0 && i < parent->inner_count; i++) {
        const struct node *next = parent->inner[i];
        if (next == NULL || next->kind != KIND_TYPEDEF) {
            break;
        }
        if (names_record(next, keyword)) {
            return next->name;
        }
    }
    return record->name;
}

static void add_member(struct buffer *out, const struct node *field, struct text type)
{
    const struct node *width = node_first_child(field);
    buffer_add_text(out, type);
    if (field->name.length > 0) {
        buffer_add_byte(out, ' ');
        buffer_add_text(out, field->name);
    }
    if (width != NULL && width->value.length > 0) {
        buffer_add_string(out, " : ");
        buffer_add_text(out, width->value);
    }
    buffer_add_string(out, "; ");
}

static struct text plain_type(struct link_walk *walk, const struct node *field)
{
    struct text type = canonical_type(&walk->types, field);
    return type.length > 0 ? type : node_type(field);
}

static void open_record(struct buffer *out, struct arena *arena, const struct node *record)
{
    buffer_start(out, arena);
    buffer_add_string(out, node_is(record, NODE_UNION) ? "union { " : "struct { ");
}

static struct text inner_members(struct link_walk *walk, const struct node *record)
{
    struct buffer out;
    open_record(&out, walk->facts.arena, record);
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *field = record->inner[i];
        if (field != NULL && field->kind == KIND_FIELD) {
            add_member(&out, field, plain_type(walk, field));
        }
    }
    buffer_add_byte(&out, '}');
    return buffer_text(&out);
}

static struct text member_type(struct link_walk *walk, const struct node *field, const struct node *nested)
{
    struct text raw = node_type(field);
    bool unnamed = nested != NULL && text_find(raw, text_of("(unnamed "), 0) < raw.length;
    return unnamed ? inner_members(walk, nested) : plain_type(walk, field);
}

static struct text record_members(struct link_walk *walk, const struct node *record)
{
    struct buffer out;
    const struct node *nested = NULL;
    open_record(&out, walk->facts.arena, record);
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *child = record->inner[i];
        nested = child != NULL && child->kind == KIND_RECORD ? child : nested;
        if (child != NULL && child->kind == KIND_FIELD) {
            add_member(&out, child, member_type(walk, child, nested));
        }
    }
    buffer_add_byte(&out, '}');
    return buffer_text(&out);
}

static void add_record(struct link_walk *walk, const struct node *parent, size_t index)
{
    const struct node *record = parent->inner[index];
    struct link_row row = {record_name(parent, index), node_is(record, NODE_UNION) ? "union" : "struct", true, {"", 0}};
    if (row.name.length > 0) {
        row.type = record_members(walk, record);
        struct pending_record *pending = list_add(walk->facts.arena, &walk->records, sizeof *pending);
        *pending = (struct pending_record){record, row, false};
    }
}

static void push(struct link_walk *walk, struct link_visit visit)
{
    struct link_visit *slot = list_add(walk->facts.arena, &walk->stack, sizeof *slot);
    *slot = visit;
}

static void visit_child(struct link_walk *walk, struct link_visit visit, size_t index)
{
    const struct node *node = visit.node->inner[index];
    if (node == NULL) {
        return;
    }
    struct declared_child child = {node, declared_scope(visit.node, node, visit.scope)};
    push(walk, (struct link_visit){node, child.scope});
    if (is_linked(&child)) {
        add_link(walk, node);
    }
    if (is_record(&child)) {
        add_record(walk, visit.node, index);
    }
}

static bool is_word_byte(char byte)
{
    return byte == '_' || (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9');
}

static void mark_named(struct link_walk *walk, struct text name)
{
    struct pending_record *records = walk->records.items;
    for (size_t i = 0; i < walk->records.count; i++) {
        if (text_equal(records[i].row.name, name) && !records[i].reached) {
            records[i].reached = true;
            list_add_text(walk->facts.arena, &walk->reached, records[i].row.type);
        }
    }
}

static void mark_tags(struct link_walk *walk, struct text type)
{
    struct text previous = {"", 0};
    size_t begin = 0;
    while (begin < type.length) {
        size_t end = begin;
        while (end < type.length && is_word_byte(type.bytes[end])) {
            end++;
        }
        struct text word = {type.bytes + begin, end - begin};
        if (word.length > 0 && (text_is(previous, "struct") || text_is(previous, "union"))) {
            mark_named(walk, word);
        }
        previous = word.length > 0 ? word : previous;
        begin = end > begin ? end : begin + 1;
    }
}

static void add_reached(struct link_walk *walk)
{
    for (size_t i = 0; i < walk->reached.count; i++) {
        struct text type = ((const struct text *)walk->reached.items)[i];
        mark_tags(walk, type);
    }
    const struct pending_record *records = walk->records.items;
    for (size_t i = 0; i < walk->records.count; i++) {
        if (records[i].reached) {
            add_row(walk, records[i].node, &records[i].row);
        }
    }
}

struct json_value *declared_links(struct unit_scan *scan)
{
    struct link_walk *walk = arena_allocate(scan->work.arena, sizeof *walk);
    memset(walk, 0, sizeof *walk);
    walk->scan = scan;
    walk->facts.arena = scan->work.arena;
    linked_types_open(&walk->types, scan->work.arena, scan->ast.root);
    push(walk, (struct link_visit){scan->ast.root, SCOPE_FILE});
    while (walk->stack.count > 0) {
        const struct link_visit *visits = walk->stack.items;
        struct link_visit visit = visits[--walk->stack.count];
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            visit_child(walk, visit, i);
        }
    }
    add_reached(walk);
    return fact_rows_unique_json(&walk->facts);
}
