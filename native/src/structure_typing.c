#include "structure_model.h"
#include "structure_types.h"

#include "buffer.h"

#include <stdlib.h>

struct conversion_walk {
    struct structure_model *model;
    bool present;
    bool absent;
    size_t involved;
};

static void note_presence(struct conversion_walk *walk, const struct structure_conversions *conversions)
{
    walk->present = walk->present || conversions->present;
    walk->absent = walk->absent || !conversions->present;
    for (size_t i = 0; i < conversions->count; i++) {
        walk->involved += conversions->items[i].typed ? conversions->items[i].type_count : 0;
    }
}

static void read_conversions(struct conversion_walk *walk, const struct structure_conversions *conversions)
{
    struct structure_typing *typing = &walk->model->typing;
    for (size_t i = 0; i < conversions->count; i++) {
        const struct structure_conversion *conversion = &conversions->items[i];
        struct text where = structure_where(walk->model->arena, conversion->file, conversion->line);
        if (!conversion->typed && !typing->has_reason) {
            struct buffer reason;
            buffer_start(&reason, walk->model->arena);
            buffer_add_text(&reason, where);
            buffer_add_string(&reason, ": a ");
            buffer_add_text(&reason, conversion->kind);
            buffer_add_string(&reason, " the scanner could not type");
            typing->reason = buffer_text(&reason);
            typing->has_reason = true;
        }
        for (size_t j = 0; conversion->typed && j < conversion->type_count; j++) {
            struct structure_involved involved = {conversion->types[j], where};
            typing->involved[typing->involved_count++] = involved;
        }
    }
}

static void visit(struct conversion_walk *walk, bool reading, const struct structure_conversions *conversions)
{
    if (reading) {
        read_conversions(walk, conversions);
    } else {
        note_presence(walk, conversions);
    }
}

static void walk_conversions(struct conversion_walk *walk, bool reading)
{
    const struct structure_model *model = walk->model;
    for (size_t i = 0; i < model->unit_count; i++) {
        visit(walk, reading, &model->loaded_units[i].unit->conversions);
    }
    for (size_t i = 0; i < model->unit_count; i++) {
        const struct structure_unit *unit = model->loaded_units[i].unit;
        for (size_t j = 0; j < unit->function_count; j++) {
            visit(walk, reading, &unit->functions[j].conversions);
        }
    }
}

static bool converted(struct structure_model *model, const struct text *type, const struct text **reason)
{
    const struct structure_typing *typing = &model->typing;
    for (size_t i = 0; i < typing->involved_count; i++) {
        bool compatible = false;
        if (!structure_type_compatible(model, type, &typing->involved[i].type, &compatible)) {
            return false;
        }
        if (compatible) {
            struct buffer text;
            buffer_start(&text, model->arena);
            buffer_add_string(&text, "a function pointer of this type is converted at ");
            buffer_add_text(&text, typing->involved[i].where);
            struct text *found = arena_allocate(model->arena, sizeof *found);
            *found = buffer_text(&text);
            *reason = found;
            return true;
        }
    }
    return true;
}

static bool decide(struct structure_model *model, const struct text *type, const struct text **reason)
{
    static const struct text unknown = {"the type of the pointer is unknown", 34};
    static const struct text wild_type = {"an unprototyped or variadic function pointer type", 49};
    bool wild = false;
    *reason = NULL;
    if (model->typing.has_reason || type == NULL) {
        *reason = model->typing.has_reason ? &model->typing.reason : &unknown;
        return true;
    }
    if (!structure_type_wild(model, *type, &wild)) {
        return false;
    }
    if (wild) {
        *reason = &wild_type;
        return true;
    }
    return converted(model, type, reason);
}

static int compare_site_types(const void *left, const void *right)
{
    const struct structure_site_entry *first = *(struct structure_site_entry *const *)left;
    const struct structure_site_entry *second = *(struct structure_site_entry *const *)right;
    if (first->type == NULL || second->type == NULL) {
        return (first->type != NULL) - (second->type != NULL);
    }
    return text_compare(*first->type, *second->type);
}

static size_t pointer_sites(struct structure_model *model, struct structure_site_entry ***sites)
{
    size_t total = 0;
    for (size_t i = 0; i < model->node_count; i++) {
        total += model->sites[i].count;
    }
    *sites = arena_allocate(model->arena, (total + 1) * sizeof **sites);
    size_t count = 0;
    for (size_t i = 0; i < model->node_count; i++) {
        for (size_t j = 0; j < model->sites[i].count; j++) {
            if (model->sites[i].items[j].pointer) {
                (*sites)[count++] = &model->sites[i].items[j];
            }
        }
    }
    qsort(*sites, count, sizeof **sites, compare_site_types);
    return count;
}

static bool site_reasons(struct structure_model *model)
{
    struct structure_site_entry **sites = NULL;
    size_t count = pointer_sites(model, &sites);
    const struct text *reason = NULL;
    for (size_t i = 0; i < count; i++) {
        if ((i == 0 || compare_site_types(&sites[i - 1], &sites[i]) != 0) && !decide(model, sites[i]->type, &reason)) {
            return false;
        }
        sites[i]->reason = reason;
    }
    return true;
}

bool structure_build_typing(struct structure_model *model)
{
    struct conversion_walk walk = {model, false, false, 0};
    struct structure_typing *typing = &model->typing;
    walk_conversions(&walk, false);
    typing->enabled = walk.present;
    typing->has_reason = walk.absent && walk.present;
    typing->reason = text_of("some facts carry no conversion list");
    typing->involved = arena_allocate(model->arena, (walk.involved + 1) * sizeof *typing->involved);
    typing->involved_count = 0;
    if (!typing->enabled) {
        return true;
    }
    walk_conversions(&walk, true);
    return site_reasons(model);
}
