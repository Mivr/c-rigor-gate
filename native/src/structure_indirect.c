#include "structure_model.h"
#include "structure_types.h"

#include "buffer.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

static int compare_optional(const struct text *left, const struct text *right)
{
    if (left == NULL || right == NULL) {
        return (left != NULL) - (right != NULL);
    }
    return text_compare(*left, *right);
}

static int compare_sites(const void *left, const void *right)
{
    const struct structure_site_entry *first = left;
    const struct structure_site_entry *second = right;
    int order = text_compare(first->file, second->file);
    order = order != 0 ? order : structure_line_compare(first->line, second->line);
    order = order != 0 ? order : text_compare(first->kind, second->kind);
    return order != 0 ? order : compare_optional(first->type, second->type);
}

static bool resolvable(const struct structure_model *model, const struct structure_node *entry, struct text target)
{
    for (size_t i = 0; i < entry->module_count; i++) {
        if (structure_resolve(model, target, entry->modules[i]).count > 0) {
            return true;
        }
    }
    return false;
}

static struct text_set readable_targets(struct arena *arena, const struct structure_function *func)
{
    struct text *targets = arena_allocate(arena, (func->vendor_count + 1) * sizeof *targets);
    size_t count = 0;
    for (size_t i = 0; i < func->vendor_count; i++) {
        if (!func->vendor[i].opaque) {
            targets[count++] = func->vendor[i].target;
        }
    }
    struct text_set set;
    text_sort(targets, count);
    size_t unique = 0;
    for (size_t i = 0; i < count; i++) {
        targets[unique] = targets[i];
        unique += unique == 0 || !text_equal(targets[unique - 1], targets[i]) ? 1 : 0;
    }
    set.items = targets;
    set.count = unique;
    return set;
}

static struct text callback_kind(struct arena *arena, struct text target)
{
    struct buffer kind;
    buffer_start(&kind, arena);
    buffer_add_string(&kind, "callback:");
    buffer_add_text(&kind, target);
    return buffer_text(&kind);
}

static size_t callback_sites(struct structure_model *model, const struct structure_node *entry, struct structure_site_entry *items)
{
    const struct structure_function *func = entry->func;
    struct text_set readable = readable_targets(model->arena, func);
    size_t count = 0;
    for (size_t i = 0; i < func->call_count; i++) {
        struct text target = func->calls[i].target;
        if (func->calls[i].fp_args && !text_set_has(&readable, target) && !resolvable(model, entry, target)) {
            struct structure_site_entry site = {func->file, func->line, callback_kind(model->arena, target), NULL, false, NULL};
            items[count++] = site;
        }
    }
    return count;
}

static void node_sites(struct structure_model *model, size_t node)
{
    const struct structure_function *func = model->nodes[node].func;
    struct structure_site_entry *items = arena_allocate(model->arena, (func->indirect.count + func->call_count + 1) * sizeof *items);
    size_t count = 0;
    for (size_t i = 0; i < func->indirect.count; i++) {
        const struct structure_site *site = &func->indirect.items[i];
        struct structure_site_entry entry = {site->file, site->line, text_of("pointer"), site->type, true, NULL};
        items[count++] = entry;
    }
    count += callback_sites(model, &model->nodes[node], items + count);
    qsort(items, count, sizeof *items, compare_sites);
    size_t unique = 0;
    for (size_t i = 0; i < count; i++) {
        if (unique == 0 || compare_sites(&items[unique - 1], &items[i]) != 0) {
            items[unique++] = items[i];
        }
    }
    model->sites[node].items = items;
    model->sites[node].count = unique;
}

void structure_build_sites(struct structure_model *model)
{
    model->sites = arena_allocate(model->arena, (model->node_count + 1) * sizeof *model->sites);
    for (size_t i = 0; i < model->node_count; i++) {
        node_sites(model, i);
    }
}

struct owned {
    struct text key;
    size_t sequence;
    const struct structure_function *func;
};

struct taken_record {
    size_t module;
    size_t node;
    const struct text *type;
};

static int compare_owned(const void *left, const void *right)
{
    const struct owned *first = left;
    const struct owned *second = right;
    int order = text_compare(first->key, second->key);
    return order != 0 ? order : (first->sequence > second->sequence) - (first->sequence < second->sequence);
}

static int compare_taken(const void *left, const void *right)
{
    const struct taken_record *first = left;
    const struct taken_record *second = right;
    if (first->module != second->module || first->node != second->node) {
        int order = first->module != second->module ? (first->module > second->module) - (first->module < second->module)
                                                    : (first->node > second->node) - (first->node < second->node);
        return order;
    }
    return compare_optional(first->type, second->type);
}

static size_t owned_functions(struct arena *arena, const struct structure *structure, struct owned **owned)
{
    size_t total = 0;
    for (size_t i = 0; i < structure->unit_count; i++) {
        total += structure->units[i].function_count;
    }
    *owned = arena_allocate(arena, (total + 1) * sizeof **owned);
    size_t count = 0;
    for (size_t i = 0; i < structure->unit_count; i++) {
        for (size_t j = 0; j < structure->units[i].function_count; j++) {
            struct owned entry = {structure->units[i].functions[j].key, count, &structure->units[i].functions[j]};
            (*owned)[count++] = entry;
        }
    }
    qsort(*owned, count, sizeof **owned, compare_owned);
    return count;
}

static const struct structure_function *last_owned(const struct owned *owned, size_t count, struct text key)
{
    size_t low = 0;
    size_t high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(owned[middle].key, key) <= 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low > 0 && text_equal(owned[low - 1].key, key) ? owned[low - 1].func : NULL;
}

struct taken_builder {
    struct structure_model *model;
    struct taken_record *records;
    size_t count;
    size_t capacity;
    size_t module;
    struct owned *owned;
    size_t owned_count;
};

static void add_taken(struct taken_builder *builder, struct taken_record record)
{
    if (builder->count == builder->capacity) {
        size_t capacity = builder->capacity * 2 + 16;
        struct taken_record *records = arena_allocate(builder->model->arena, capacity * sizeof *records);
        if (builder->count > 0) {
            memcpy(records, builder->records, builder->count * sizeof *records);
        }
        builder->records = records;
        builder->capacity = capacity;
    }
    builder->records[builder->count++] = record;
}

static void taken_refs(struct taken_builder *builder, const struct structure_sites *refs)
{
    size_t module = builder->module;
    for (size_t i = 0; i < refs->count; i++) {
        const struct structure_function *func = last_owned(builder->owned, builder->owned_count, refs->items[i].target);
        if (func == NULL) {
            continue;
        }
        size_t node = structure_node_of(builder->model, refs->items[i].target, module);
        struct taken_record own = {module, node, func->type};
        struct taken_record referenced = {module, node, refs->items[i].type};
        add_taken(builder, own);
        add_taken(builder, referenced);
    }
}

static void module_taken(struct taken_builder *builder, size_t module)
{
    const struct structure *structure = builder->model->graded[module];
    builder->module = module;
    builder->owned_count = owned_functions(builder->model->arena, structure, &builder->owned);
    for (size_t i = 0; i < structure->unit_count; i++) {
        const struct structure_unit *unit = &structure->units[i];
        taken_refs(builder, &unit->refs);
        for (size_t j = 0; j < unit->function_count; j++) {
            taken_refs(builder, &unit->functions[j].refs);
        }
    }
}

static void group_taken(struct structure_model *model, const struct taken_builder *builder)
{
    const struct text **pool = arena_allocate(model->arena, (builder->count + 1) * sizeof *pool);
    size_t used = 0;
    model->taken = arena_allocate(model->arena, (builder->count + 1) * sizeof *model->taken);
    model->taken_count = 0;
    for (size_t i = 0; i < builder->count; i++) {
        const struct taken_record *record = &builder->records[i];
        struct structure_taken *last = model->taken_count == 0 ? NULL : &model->taken[model->taken_count - 1];
        if (last == NULL || last->module != record->module || last->node != record->node) {
            struct structure_taken entry = {record->module, record->node, pool + used, 0};
            model->taken[model->taken_count++] = entry;
            last = &model->taken[model->taken_count - 1];
        } else if (compare_optional(last->types[last->type_count - 1], record->type) == 0) {
            continue;
        }
        pool[used++] = record->type;
        last->type_count++;
    }
}

void structure_build_taken(struct structure_model *model)
{
    struct taken_builder builder = {model, NULL, 0, 0, 0, NULL, 0};
    for (size_t i = 0; i < model->graded_count; i++) {
        module_taken(&builder, i);
    }
    if (builder.count > 0) {
        qsort(builder.records, builder.count, sizeof *builder.records, compare_taken);
    }
    group_taken(model, &builder);
}
