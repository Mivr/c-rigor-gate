#include "c_types.h"

#include "pytext.h"

#include <stdlib.h>
#include <string.h>

struct record_types {
    struct list types;
};

static unsigned type_name(struct c_types *types, struct text type)
{
    return names_add(types->names, type);
}

static void add_type(struct arena *arena, struct list *types, unsigned type)
{
    unsigned *slot = list_add(arena, types, sizeof *slot);
    *slot = type;
}

static void add_types(struct arena *arena, struct list *types, const struct list *added)
{
    const unsigned *items = added->items;
    for (size_t i = 0; i < added->count; i++) {
        add_type(arena, types, items[i]);
    }
}

static bool is_unnamed_record(const struct node *node)
{
    return node->kind == KIND_RECORD && node->name.length == 0 && node_is(node, NODE_COMPLETE);
}

static void add_member(struct c_types *types, struct list *members, const struct node *field, const struct node *record)
{
    struct arena *arena = types->work.arena;
    struct type_member *member = list_add(arena, members, sizeof *member);
    if (record == NULL) {
        member->type = type_name(types, field->type);
        add_type(arena, &member->types, member->type);
        return;
    }
    member->is_record = true;
    struct list nested = c_type_members(types, record);
    const struct type_member *items = nested.items;
    for (size_t i = 0; i < nested.count; i++) {
        add_types(arena, &member->types, &items[i].types);
    }
}

struct list c_type_members(struct c_types *types, const struct node *record)
{
    struct list members = {NULL, 0, 0};
    struct list pending = {NULL, 0, 0};
    size_t used = 0;
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *child = record->inner[i];
        if (child != NULL && is_unnamed_record(child)) {
            const struct node **slot = list_add(types->work.arena, &pending, sizeof *slot);
            *slot = child;
        } else if (child != NULL && child->kind == KIND_FIELD) {
            bool unnamed = used < pending.count && type_has_unnamed(child->type) && !text_contains(child->type, "*");
            const struct node *const *records = pending.items;
            add_member(types, &members, child, unnamed ? records[used] : NULL);
            used += unnamed ? 1 : 0;
        }
    }
    return members;
}

static void note_typedef(struct c_types *types, const struct node *node)
{
    if (!starts_alphabetic(node->name) && node->name.bytes[0] != '_') {
        return;
    }
    unsigned name = type_name(types, node->name);
    unsigned written = node->type.bytes == NULL ? NAME_NONE : type_name(types, node->type);
    if (!id_map_add(types->work.arena, &types->typedefs, name, written)) {
        unsigned *known = id_map_value(&types->typedefs, name);
        *known = *known == written ? written : NAME_NONE;
    }
}

static void note_members(struct c_types *types, struct id_map *index, unsigned name, const struct node *node)
{
    struct arena *arena = types->work.arena;
    if (id_map_add(arena, index, name, (unsigned)types->records.count)) {
        list_add(arena, &types->records, sizeof(struct record_types));
    }
    struct record_types *records = types->records.items;
    struct record_types *record = &records[*id_map_value(index, name)];
    struct list members = c_type_members(types, node);
    const struct type_member *items = members.items;
    for (size_t i = 0; i < members.count; i++) {
        add_types(arena, &record->types, &items[i].types);
    }
}

static void note_record(struct c_types *types, const struct node *node)
{
    struct buffer key;
    buffer_start(&key, types->work.arena);
    buffer_add_text(&key, node->tag.bytes == NULL ? text_of("struct") : node->tag);
    buffer_add_byte(&key, ' ');
    buffer_add_text(&key, node->name);
    note_members(types, &types->record_index, type_name(types, buffer_text(&key)), node);
}

static bool names_by_typedef(const struct node *next)
{
    size_t length = next->type.length;
    bool longer = next->kind == KIND_TYPEDEF && length > next->name.length;
    return longer && text_ends_with(next->type, next->name) && next->type.bytes[length - next->name.length - 1] == ' ';
}

static void note_unnamed(struct c_types *types, const struct node *record, const struct node *next)
{
    if (next == NULL || !is_unnamed_record(record)) {
        return;
    }
    struct text place = c_type_unnamed_place(next->type);
    if (place.length > 0) {
        note_members(types, &types->unnamed_index, type_name(types, place), record);
    } else if (names_by_typedef(next)) {
        note_members(types, &types->unnamed_index, type_name(types, next->type), record);
    }
}

static void note_node(struct c_types *types, const struct node *node)
{
    if (node->kind == KIND_TYPEDEF && node->name.length > 0) {
        note_typedef(types, node);
    } else if (node->kind == KIND_RECORD && node->name.length > 0 && node_is(node, NODE_COMPLETE)) {
        note_record(types, node);
    } else if (node->kind == KIND_VARIABLE && node->name.length > 0) {
        c_type_note_variable(types, node);
    }
}

static void note_types(struct c_types *types, const struct node *node)
{
    note_node(types, node);
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL) {
            note_types(types, node->inner[i]);
            note_unnamed(types, node->inner[i], i + 1 < node->inner_count ? node->inner[i + 1] : NULL);
        }
    }
}

void c_types_open(struct c_types *types, struct unit_files *files, struct node *root)
{
    memset(types, 0, sizeof *types);
    types->work = files->work;
    types->names = files->names;
    type_vocabulary_open(&types->vocabulary, types->names);
    note_types(types, root);
}

struct named_type {
    struct text spelling;
    unsigned name;
};

static int compare_types(const void *left, const void *right)
{
    const struct named_type *first = left;
    const struct named_type *second = right;
    return text_compare(first->spelling, second->spelling);
}

static struct type_set sorted_set(struct c_types *types, const struct list *found)
{
    struct arena *arena = types->work.arena;
    const unsigned *items = found->items;
    struct named_type *named = arena_allocate(arena, found->count * sizeof *named);
    struct type_set set = {true, arena_allocate(arena, found->count * sizeof *set.items), 0};
    for (size_t i = 0; i < found->count; i++) {
        named[i].name = items[i];
        named[i].spelling = names_spelling(types->names, items[i]);
    }
    if (found->count > 1) {
        qsort(named, found->count, sizeof *named, compare_types);
    }
    for (size_t i = 0; i < found->count; i++) {
        if (i == 0 || named[i].name != named[i - 1].name) {
            set.items[set.count++] = named[i].name;
        }
    }
    return set;
}

struct type_set type_set_join(struct c_types *types, const struct type_set *left, const struct type_set *right)
{
    struct list both = {NULL, 0, 0};
    struct list parts[] = {{left->items, left->count, left->count}, {right->items, right->count, right->count}};
    add_types(types->work.arena, &both, &parts[0]);
    add_types(types->work.arena, &both, &parts[1]);
    return sorted_set(types, &both);
}

struct type_set c_type_functions(struct c_types *types, struct text type)
{
    const struct type_facts *facts = c_type_shape(types, type_name(types, type));
    struct list found = {NULL, 0, 0};
    if (facts->shape == SHAPE_FUNCTION) {
        add_type(types->work.arena, &found, facts->shape_name);
    }
    struct type_set set = sorted_set(types, &found);
    set.known = facts->shape != SHAPE_UNKNOWN;
    return set;
}

struct record_walk {
    struct list pending;
    struct list found;
    struct id_map seen;
};

static bool visit_member_type(struct c_types *types, struct record_walk *walk, unsigned type)
{
    const struct type_facts *facts = c_type_shape(types, type);
    const struct record_types *records = types->records.items;
    const unsigned *index = facts->shape == SHAPE_RECORD ? id_map_value(&types->record_index, facts->shape_name) : NULL;
    if (facts->shape == SHAPE_FUNCTION) {
        add_type(types->work.arena, &walk->found, facts->shape_name);
    }
    if (index != NULL && id_map_add(types->work.arena, &walk->seen, *index, 0)) {
        add_types(types->work.arena, &walk->pending, &records[*index].types);
    }
    return facts->shape != SHAPE_UNKNOWN && facts->shape != SHAPE_UNNAMED_RECORD;
}

struct type_set c_type_member_functions(struct c_types *types, const struct type_member *member)
{
    struct record_walk walk = {{NULL, 0, 0}, {NULL, 0, 0}, {{NULL, 0, 0}, NULL, 0}};
    add_types(types->work.arena, &walk.pending, &member->types);
    for (size_t i = 0; i < walk.pending.count; i++) {
        const unsigned *pending = walk.pending.items;
        if (!visit_member_type(types, &walk, pending[i])) {
            const struct type_set unknown = {false, NULL, 0};
            return unknown;
        }
    }
    return sorted_set(types, &walk.found);
}

bool type_tokens_equal(const struct type_tokens *left, const struct type_tokens *right)
{
    bool same = left->known == right->known && left->count == right->count;
    return same && (left->count == 0 || memcmp(left->items, right->items, left->count * sizeof *left->items) == 0);
}

static const unsigned *record_of(struct c_types *types, const struct type_facts *facts, unsigned type)
{
    if (facts->shape == SHAPE_RECORD) {
        const unsigned *index = id_map_value(&types->record_index, facts->shape_name);
        return index != NULL ? index : id_map_value(&types->unnamed_index, facts->shape_name);
    }
    struct text place = c_type_unnamed_place(names_spelling(types->names, type));
    return place.length == 0 || facts->shape != SHAPE_UNNAMED_RECORD ? NULL : id_map_value(&types->unnamed_index, type_name(types, place));
}

static bool holds_in(struct c_types *types, struct record_walk *walk, unsigned type, unsigned record)
{
    const struct type_facts *facts = c_type_shape(types, type);
    if (facts->shape == SHAPE_RECORD && facts->shape_name == record) {
        return true;
    }
    struct list named = c_type_typedef_types(types, type);
    struct list unwrapped = c_type_typeof_types(types, type);
    add_types(types->work.arena, &walk->pending, &named);
    add_types(types->work.arena, &walk->pending, &unwrapped);
    const unsigned *index = record_of(types, facts, type);
    if (index != NULL && id_map_add(types->work.arena, &walk->seen, *index, 0)) {
        const struct record_types *records = types->records.items;
        add_types(types->work.arena, &walk->pending, &records[*index].types);
    }
    return false;
}

bool c_type_holds_record(struct c_types *types, struct text type, struct text record)
{
    struct record_walk walk = {{NULL, 0, 0}, {NULL, 0, 0}, {{NULL, 0, 0}, NULL, 0}};
    struct id_map visited = {{NULL, 0, 0}, NULL, 0};
    unsigned wanted = type_name(types, record);
    if (type.length > 0) {
        add_type(types->work.arena, &walk.pending, type_name(types, type));
    }
    for (size_t i = 0; i < walk.pending.count; i++) {
        const unsigned *pending = walk.pending.items;
        bool fresh = id_map_add(types->work.arena, &visited, pending[i], 0);
        if (fresh && holds_in(types, &walk, pending[i], wanted)) {
            return true;
        }
    }
    return false;
}
