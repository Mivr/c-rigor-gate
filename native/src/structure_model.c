#include "structure_model.h"

#include "buffer.h"

#include <stdlib.h>
#include <string.h>

struct node_record {
    struct text handle;
    const struct structure_function *func;
    size_t module;
    size_t sequence;
};

struct definition_record {
    struct structure_ident ident;
    const struct structure_function *func;
    size_t module;
    size_t order;
};

struct file_record {
    const struct structure_file *fact;
    size_t module;
    size_t sequence;
};

bool structure_is_binary(const struct structure *structure)
{
    return text_is(structure->kind, "c_binary") || text_is(structure->kind, "c_sim");
}

static int compare_node_records(const void *left, const void *right)
{
    const struct node_record *first = left;
    const struct node_record *second = right;
    int order = text_compare(first->handle, second->handle);
    return order != 0 ? order : (first->sequence > second->sequence) - (first->sequence < second->sequence);
}

static int compare_file_records(const void *left, const void *right)
{
    const struct file_record *first = left;
    const struct file_record *second = right;
    int order = text_compare(first->fact->path, second->fact->path);
    return order != 0 ? order : (first->sequence > second->sequence) - (first->sequence < second->sequence);
}

static struct text node_id(struct arena *arena, struct text key, const struct structure *structure)
{
    if (!structure_is_binary(structure)) {
        return key;
    }
    struct buffer joined;
    buffer_start(&joined, arena);
    buffer_add_text(&joined, key);
    buffer_add_byte(&joined, '@');
    buffer_add_text(&joined, structure->label);
    return buffer_text(&joined);
}

static void flatten_units(struct structure_model *model)
{
    size_t units = 0;
    for (size_t i = 0; i < model->graded_count; i++) {
        units += model->graded[i]->unit_count;
    }
    model->units = arena_allocate(model->arena, (units + 1) * sizeof *model->units);
    model->unit_count = 0;
    for (size_t i = 0; i < model->graded_count; i++) {
        for (size_t j = 0; j < model->graded[i]->unit_count; j++) {
            model->units[model->unit_count].module = i;
            model->units[model->unit_count++].unit = &model->graded[i]->units[j];
        }
    }
}

static void flatten(struct structure_model *model)
{
    flatten_units(model);
    size_t functions = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        functions += model->units[i].unit->function_count;
    }
    model->functions = arena_allocate(model->arena, (functions + 1) * sizeof *model->functions);
    model->function_count = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        for (size_t j = 0; j < model->units[i].unit->function_count; j++) {
            model->functions[model->function_count].module = model->units[i].module;
            model->functions[model->function_count++].func = &model->units[i].unit->functions[j];
        }
    }
}

static void flatten_loaded(struct structure_model *model)
{
    model->loaded_units = arena_allocate(model->arena, (model->unit_count + 1) * sizeof *model->loaded_units);
    size_t count = 0;
    for (size_t i = 0; i < model->graded_count; i++) {
        for (size_t j = 0; j < model->loaded[i]->unit_count; j++) {
            struct structure_unit_ref unit = {i, &model->loaded[i]->units[j]};
            model->loaded_units[count++] = unit;
        }
    }
}

static int compare_idents(const void *left, const void *right)
{
    const struct structure_ident *first = left;
    const struct structure_ident *second = right;
    int order = text_compare(first->file, second->file);
    return order != 0 ? order : structure_line_compare(first->line, second->line);
}

static int compare_definitions(const void *left, const void *right)
{
    const struct definition_record *first = left;
    const struct definition_record *second = right;
    int order = compare_idents(&first->ident, &second->ident);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static struct definition_record *sorted_definitions(struct arena *arena, const struct node_record *records, size_t count)
{
    struct definition_record *definitions = arena_allocate(arena, count * sizeof *definitions);
    for (size_t i = 0; i < count; i++) {
        struct definition_record definition = {{records[i].func->file, records[i].func->line}, records[i].func, records[i].module, i};
        definitions[i] = definition;
    }
    qsort(definitions, count, sizeof *definitions, compare_definitions);
    return definitions;
}

static void group_definitions(struct structure_model *model, const struct node_record *records, size_t count, struct structure_node *node)
{
    struct definition_record *definitions = sorted_definitions(model->arena, records, count);
    node->idents = arena_allocate(model->arena, count * sizeof *node->idents);
    node->defined = arena_allocate(model->arena, count * sizeof *node->defined);
    node->defined_modules = arena_allocate(model->arena, count * sizeof *node->defined_modules);
    node->ident_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (node->ident_count == 0 || compare_idents(&node->idents[node->ident_count - 1], &definitions[i].ident) != 0) {
            node->idents[node->ident_count] = definitions[i].ident;
            node->defined[node->ident_count] = definitions[i].func;
            node->defined_modules[node->ident_count++] = definitions[i].module;
        }
    }
}

static void group_node(struct structure_model *model, const struct node_record *records, size_t count, struct structure_node *node)
{
    node->handle = records[0].handle;
    node->func = records[0].func;
    node->name = json_string(model->arena, node->func->name);
    node->modules = arena_allocate(model->arena, count * sizeof *node->modules);
    node->module_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (node->module_count == 0 || node->modules[node->module_count - 1] != records[i].module) {
            node->modules[node->module_count++] = records[i].module;
        }
    }
    group_definitions(model, records, count, node);
}

static void build_nodes(struct structure_model *model)
{
    size_t total = model->function_count;
    struct node_record *records = arena_allocate(model->arena, (total + 1) * sizeof *records);
    for (size_t i = 0; i < total; i++) {
        const struct structure_function_ref *ref = &model->functions[i];
        struct node_record record = {node_id(model->arena, ref->func->key, model->graded[ref->module]), ref->func, ref->module, i};
        records[i] = record;
    }
    qsort(records, total, sizeof *records, compare_node_records);
    model->nodes = arena_allocate(model->arena, (total + 1) * sizeof *model->nodes);
    model->node_count = 0;
    size_t start = 0;
    while (start < total) {
        size_t end = start + 1;
        while (end < total && text_equal(records[end].handle, records[start].handle)) {
            end++;
        }
        group_node(model, records + start, end - start, &model->nodes[model->node_count++]);
        start = end;
    }
}

static void group_files(struct structure_model *model, struct file_record *records, size_t count)
{
    qsort(records, count, sizeof *records, compare_file_records);
    model->files = arena_allocate(model->arena, (count + 1) * sizeof *model->files);
    model->file_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || !text_equal(records[i].fact->path, records[i - 1].fact->path)) {
            model->files[model->file_count].fact = records[i].fact;
            model->files[model->file_count++].first_module = records[i].module;
        }
    }
}

static void build_files(struct structure_model *model)
{
    size_t total = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        total += model->units[i].unit->file_count;
    }
    struct file_record *records = arena_allocate(model->arena, (total + 1) * sizeof *records);
    size_t count = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        for (size_t j = 0; j < model->units[i].unit->file_count; j++) {
            records[count].fact = &model->units[i].unit->files[j];
            records[count].module = model->units[i].module;
            records[count].sequence = count;
            count++;
        }
    }
    group_files(model, records, count);
}

static int compare_keys(const void *left, const void *right)
{
    const struct structure_key *first = left;
    const struct structure_key *second = right;
    int order = text_compare(first->key, second->key);
    return order != 0 ? order : (first->node > second->node) - (first->node < second->node);
}

static void build_keys(struct structure_model *model)
{
    model->keys = arena_allocate(model->arena, (model->node_count + 1) * sizeof *model->keys);
    model->key_count = model->node_count;
    for (size_t i = 0; i < model->node_count; i++) {
        struct structure_key key = {model->nodes[i].func->key, i};
        model->keys[i] = key;
    }
    qsort(model->keys, model->key_count, sizeof *model->keys, compare_keys);
}

static int compare_positions(const void *left, const void *right)
{
    const struct structure *first = *(const struct structure *const *)left;
    const struct structure *second = *(const struct structure *const *)right;
    return (first->position > second->position) - (first->position < second->position);
}

void structure_build_model(struct structure_model *model, const struct structure_set *set)
{
    model->graded = arena_allocate(model->arena, (set->count + 1) * sizeof *model->graded);
    model->loaded = arena_allocate(model->arena, (set->count + 1) * sizeof *model->loaded);
    model->graded_count = 0;
    for (size_t i = 0; i < set->count; i++) {
        if (!structure_is_exempt(&set->items[i])) {
            model->graded[model->graded_count] = &set->items[i];
            model->loaded[model->graded_count++] = &set->items[i];
        }
    }
    qsort(model->loaded, model->graded_count, sizeof *model->loaded, compare_positions);
    flatten(model);
    flatten_loaded(model);
    build_nodes(model);
    build_files(model);
    build_keys(model);
    structure_build_graph(model);
}
