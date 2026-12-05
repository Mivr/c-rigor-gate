#include "function_keys.h"

#include <string.h>

static unsigned *parent_of(const struct function_keys *keys, unsigned place)
{
    unsigned *parents = keys->parents.items;
    return &parents[place];
}

static unsigned place_of(struct function_keys *keys, unsigned identity)
{
    struct arena *arena = keys->files->work.arena;
    unsigned fresh = (unsigned)keys->parents.count;
    if (id_map_add(arena, &keys->index, identity, fresh)) {
        unsigned *parent = list_add(arena, &keys->parents, sizeof *parent);
        *parent = fresh;
        list_add(arena, &keys->groups, sizeof(struct function_group));
        return fresh;
    }
    return *id_map_value(&keys->index, identity);
}

static unsigned root_of(struct function_keys *keys, unsigned identity)
{
    unsigned place = place_of(keys, identity);
    while (*parent_of(keys, place) != place) {
        *parent_of(keys, place) = *parent_of(keys, *parent_of(keys, place));
        place = *parent_of(keys, place);
    }
    return place;
}

static void note_function(struct function_keys *keys, struct id_map *seen, struct node *node)
{
    struct arena *arena = keys->files->work.arena;
    unsigned root = root_of(keys, node->identity);
    if (id_map_add(arena, seen, node->identity, 0)) {
        struct node **slot = list_add(arena, &keys->nodes, sizeof *slot);
        *slot = node;
    }
    if (node->previous != NAME_NONE) {
        unsigned previous = root_of(keys, node->previous);
        *parent_of(keys, root) = previous;
    }
}

static void note_functions(struct function_keys *keys, struct id_map *seen, struct node *node)
{
    if (node->kind == KIND_FUNCTION && node->identity != NAME_NONE) {
        note_function(keys, seen, node);
    }
    for (size_t i = node->inner_count; i > 0; i--) {
        if (node->inner[i - 1] != NULL) {
            note_functions(keys, seen, node->inner[i - 1]);
        }
    }
}

void function_keys_open(struct function_keys *keys, struct unit_files *files, struct node *root)
{
    struct id_map seen = {{NULL, 0, 0}, NULL, 0};
    memset(keys, 0, sizeof *keys);
    keys->files = files;
    note_functions(keys, &seen, root);
    struct node *const *nodes = keys->nodes.items;
    for (size_t i = 0; i < keys->nodes.count; i++) {
        struct function_group *groups = keys->groups.items;
        struct function_group *group = &groups[root_of(keys, nodes[i]->identity)];
        struct node **slot = list_add(files->work.arena, &group->members, sizeof *slot);
        *slot = nodes[i];
    }
}

static struct function_group *group_of(struct function_keys *keys, const struct node *declaration)
{
    if (declaration->identity == NAME_NONE) {
        return NULL;
    }
    unsigned root = root_of(keys, declaration->identity);
    struct function_group *groups = keys->groups.items;
    return &groups[root];
}

static bool has_static(const struct function_group *group)
{
    struct node *const *members = group->members.items;
    for (size_t i = 0; i < group->members.count; i++) {
        if (node_is(members[i], NODE_STATIC)) {
            return true;
        }
    }
    return false;
}

static const struct node *first_definition(const struct function_group *group)
{
    struct node *const *members = group->members.items;
    for (size_t i = 0; i < group->members.count; i++) {
        if (node_body(members[i]) != NULL) {
            return members[i];
        }
    }
    return NULL;
}

static struct text definition_file(struct function_keys *keys, const struct node *node)
{
    if (node->location.present && node->location.expansion.file != NULL) {
        return unit_files_show(keys->files, node->location.expansion.file);
    }
    struct buffer message;
    buffer_start(&message, keys->files->work.arena);
    buffer_add_string(&message, "function ");
    buffer_add_text(&message, node->name.bytes == NULL ? text_of("None") : node->name);
    buffer_add_string(&message, " has no location");
    work_fail(keys->files->work, "ScanError", &message);
    return text_of("");
}

static struct text static_key(struct function_keys *keys, const struct function_group *group, struct text name)
{
    const struct node *definition = first_definition(group);
    struct buffer key;
    buffer_start(&key, keys->files->work.arena);
    buffer_add_string(&key, "static:");
    buffer_add_text(&key, definition == NULL ? text_of("?") : definition_file(keys, definition));
    buffer_add_byte(&key, ':');
    buffer_add_text(&key, name);
    return buffer_text(&key);
}

static const struct node *first_alias(const struct function_group *group)
{
    struct node *const *members = group->members.items;
    for (size_t i = 0; i < group->members.count; i++) {
        for (size_t j = 0; j < members[i]->inner_count; j++) {
            const struct node *child = members[i]->inner[j];
            if (child != NULL && child->kind == KIND_ALIAS_ATTRIBUTE && node_is(child, NODE_HAS_ALIAS)) {
                return child;
            }
        }
    }
    return NULL;
}

static struct text linked_name(const struct function_group *group, bool defined)
{
    struct node *const *members = group->members.items;
    for (size_t i = 0; i < group->members.count; i++) {
        if (members[i]->linked_name.length > 0 && (!defined || node_body(members[i]) != NULL)) {
            return members[i]->linked_name;
        }
    }
    return text_of("");
}

static struct text external_key(const struct function_group *group, struct text name)
{
    const struct node *alias = first_alias(group);
    if (alias != NULL) {
        return alias->linked_name;
    }
    struct text linked = linked_name(group, true);
    linked = linked.length > 0 ? linked : linked_name(group, false);
    return linked.length > 0 ? linked : name;
}

struct text function_key(struct function_keys *keys, const struct node *declaration)
{
    struct function_group *group = group_of(keys, declaration);
    struct text name = declaration->name.bytes == NULL ? text_of("") : declaration->name;
    if (group == NULL) {
        return name;
    }
    if (!group->has_key) {
        bool is_static = has_static(group);
        struct text key = is_static ? static_key(keys, group, name) : external_key(group, name);
        group->key = key;
        group->has_key = true;
    }
    return group->key;
}

struct text function_vendor_library(struct function_keys *keys, const struct node *declaration)
{
    const struct function_group *group = group_of(keys, declaration);
    size_t count = group == NULL ? 0 : group->members.count;
    for (size_t i = 0; i < count; i++) {
        struct node *const *members = group->members.items;
        const struct unit_file *file = members[i]->location.expansion.file;
        if (file != NULL && file->vendor_library.length > 0) {
            return file->vendor_library;
        }
    }
    return text_of("");
}

bool function_is_static(struct function_keys *keys, const struct node *function)
{
    const struct function_group *group = group_of(keys, function);
    if (group == NULL) {
        work_fail_literal(keys->files->work, "KeyError", "'id'");
        return false;
    }
    return group->members.count > 0 ? has_static(group) : node_is(function, NODE_STATIC);
}

bool is_system_spot(const struct spot *spot)
{
    return spot->present && spot->expansion.file != NULL && spot->expansion.file->system;
}

size_t function_definition_count(const struct function_keys *keys)
{
    struct node *const *nodes = keys->nodes.items;
    size_t count = 0;
    for (size_t i = 0; i < keys->nodes.count; i++) {
        bool own = !node_is(nodes[i], NODE_IMPLICIT) && !is_system_spot(&nodes[i]->location);
        count += own && node_body(nodes[i]) != NULL ? 1 : 0;
    }
    return count;
}
