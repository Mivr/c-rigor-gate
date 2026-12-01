#include "structure_model.h"
#include "structure_types.h"

#include "buffer.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

struct vendor_record {
    struct text lib;
    size_t node;
    struct json_value *line;
    struct text target;
};

struct vendor_records {
    struct vendor_record *items;
    size_t count;
    size_t capacity;
};

static struct text site_text(struct arena *arena, const struct structure_site_entry *site)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_text(&text, structure_where(arena, site->file, site->line));
    buffer_add_byte(&text, ' ');
    buffer_add_text(&text, site->kind);
    return buffer_text(&text);
}

struct json_value *structure_site_texts(struct structure_model *model, size_t node)
{
    struct json_value *texts = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < model->sites[node].count; i++) {
        json_append(model->arena, texts, json_string(model->arena, site_text(model->arena, &model->sites[node].items[i])));
    }
    return texts;
}

static bool may_reach(struct structure_model *model, const struct structure_site_entry *site, const struct structure_taken *taken, bool *reach)
{
    *reach = true;
    if (!model->typing.enabled || !site->pointer || site->reason != NULL || taken->types[0] == NULL) {
        return true;
    }
    *reach = false;
    for (size_t i = 0; i < taken->type_count; i++) {
        bool compatible = false;
        if (!structure_type_compatible(model, site->type, taken->types[i], &compatible)) {
            return false;
        }
        *reach = *reach || compatible;
    }
    return true;
}

struct reach {
    size_t module;
    size_t target;
    size_t caller;
    struct json_value *sites;
};

static void reach_finding(struct structure_model *model, const struct structure_bfs *bfs, const struct reach *reach)
{
    const struct structure_function *target = model->nodes[reach->target].func;
    const struct structure_function *origin = model->nodes[reach->caller].func;
    struct json_value *finding = structure_finding(model, "indirect-cycle-possible", SEVERITY_ERROR);
    structure_put(model, finding, "module", model->graded[reach->module]->label);
    structure_put(model, finding, "function", target->name);
    structure_put(model, finding, "file", target->file);
    structure_put_value(model, finding, "line", target->line);
    structure_put(model, finding, "caller", origin->name);
    structure_put(model, finding, "caller_file", origin->file);
    structure_put_value(model, finding, "sites", reach->sites);
    structure_put_value(model, finding, "path", structure_path_names(model, bfs, reach->caller));
}

static bool caller_finding(struct structure_model *model, const struct structure_taken *taken, const struct structure_bfs *bfs, size_t caller)
{
    struct json_value *sites = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < model->sites[caller].count; i++) {
        const struct structure_site_entry *site = &model->sites[caller].items[i];
        bool reach = false;
        if (!may_reach(model, site, taken, &reach)) {
            return false;
        }
        if (reach) {
            json_append(model->arena, sites, json_string(model->arena, site_text(model->arena, site)));
        }
    }
    struct reach reach = {taken->module, taken->node, caller, sites};
    if (sites->count > 0) {
        reach_finding(model, bfs, &reach);
    }
    return true;
}

bool structure_indirect_findings(struct structure_model *model)
{
    struct structure_bfs bfs;
    structure_bfs_start(model->arena, model->node_count, &bfs);
    for (size_t i = 0; i < model->taken_count; i++) {
        structure_bfs_run(model, &bfs, model->taken[i].node);
        for (size_t j = 0; j < bfs.count; j++) {
            size_t caller = bfs.queue[j];
            if (model->sites[caller].count > 0 && !caller_finding(model, &model->taken[i], &bfs, caller)) {
                return false;
            }
        }
    }
    return true;
}

static void add_vendor(struct arena *arena, struct vendor_records *records, struct vendor_record record)
{
    if (records->count == records->capacity) {
        size_t capacity = records->capacity * 2 + 16;
        struct vendor_record *items = arena_allocate(arena, capacity * sizeof *items);
        if (records->count > 0) {
            memcpy(items, records->items, records->count * sizeof *items);
        }
        records->items = items;
        records->capacity = capacity;
    }
    records->items[records->count++] = record;
}

static int compare_vendor(const void *left, const void *right)
{
    const struct vendor_record *first = left;
    const struct vendor_record *second = right;
    int order = text_compare(first->lib, second->lib);
    order = order != 0 ? order : (first->node > second->node) - (first->node < second->node);
    order = order != 0 || first->line == NULL || second->line == NULL ? order : structure_line_compare(first->line, second->line);
    return order != 0 ? order : text_compare(first->target, second->target);
}

static void sort_vendor(struct vendor_records *records)
{
    if (records->count > 0) {
        qsort(records->items, records->count, sizeof *records->items, compare_vendor);
    }
}

static void passes_of(struct structure_model *model, const struct structure_vendor *vendor, size_t module, struct vendor_records *passed)
{
    struct vendor_record record = {vendor->lib, (size_t)-1, NULL, {"", 0}};
    if (vendor->pass_count > 0) {
        add_vendor(model->arena, passed, record);
    }
    for (size_t i = 0; i < vendor->pass_count; i++) {
        struct structure_resolved resolved = structure_resolve(model, vendor->passes[i], module);
        for (size_t j = 0; j < resolved.count; j++) {
            record.node = structure_resolved_at(&resolved, j);
            add_vendor(model->arena, passed, record);
        }
    }
}

static void passed_nodes(struct structure_model *model, size_t node, struct vendor_records *passed)
{
    const struct structure_node *entry = &model->nodes[node];
    for (size_t i = 0; i < entry->module_count; i++) {
        for (size_t j = 0; j < entry->func->vendor_count; j++) {
            passes_of(model, &entry->func->vendor[j], entry->modules[i], passed);
        }
    }
}

static void collect_vendor(struct structure_model *model, struct vendor_records *calls, struct vendor_records *passed)
{
    for (size_t i = 0; i < model->node_count; i++) {
        const struct structure_function *func = model->nodes[i].func;
        for (size_t j = 0; j < func->vendor_count; j++) {
            struct vendor_record record = {func->vendor[j].lib, i, func->vendor[j].line, func->vendor[j].target};
            add_vendor(model->arena, calls, record);
        }
        passed_nodes(model, i, passed);
    }
    sort_vendor(calls);
    sort_vendor(passed);
}

static struct text library_site(struct arena *arena, const struct structure_function *origin, const struct vendor_record *call)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_text(&text, structure_where(arena, origin->file, call->line));
    buffer_add_string(&text, " callback:");
    buffer_add_text(&text, call->target);
    buffer_add_string(&text, " (library ");
    buffer_add_text(&text, call->lib);
    buffer_add_byte(&text, ')');
    return buffer_text(&text);
}

static void library_finding(struct structure_model *model, const struct structure_bfs *bfs, size_t node, const struct vendor_records *calls)
{
    const struct structure_function *origin = model->nodes[calls->items[0].node].func;
    struct json_value *sites = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < calls->count; i++) {
        json_append(model->arena, sites, json_string(model->arena, library_site(model->arena, origin, &calls->items[i])));
    }
    struct reach reach = {model->nodes[node].modules[0], node, calls->items[0].node, sites};
    reach_finding(model, bfs, &reach);
}

static void passed_findings(struct structure_model *model, struct structure_bfs *bfs, size_t node, const struct vendor_records *calls)
{
    structure_bfs_run(model, bfs, node);
    size_t start = 0;
    while (start < calls->count) {
        size_t end = start + 1;
        while (end < calls->count && calls->items[end].node == calls->items[start].node) {
            end++;
        }
        struct vendor_records group = {calls->items + start, end - start, 0};
        if (structure_bfs_seen(bfs, calls->items[start].node)) {
            library_finding(model, bfs, node, &group);
        }
        start = end;
    }
}

static struct vendor_records lib_calls(const struct vendor_records *calls, struct text lib)
{
    struct vendor_records found = {calls->items, 0, 0};
    size_t start = 0;
    while (start < calls->count && text_compare(calls->items[start].lib, lib) < 0) {
        start++;
    }
    found.items = calls->items + start;
    while (start + found.count < calls->count && text_equal(calls->items[start + found.count].lib, lib)) {
        found.count++;
    }
    return found;
}

void structure_library_findings(struct structure_model *model)
{
    struct vendor_records calls = {NULL, 0, 0};
    struct vendor_records passed = {NULL, 0, 0};
    collect_vendor(model, &calls, &passed);
    struct structure_bfs bfs;
    structure_bfs_start(model->arena, model->node_count, &bfs);
    for (size_t i = 0; i < passed.count; i++) {
        const struct vendor_record *record = &passed.items[i];
        bool repeated = i > 0 && text_equal(record->lib, passed.items[i - 1].lib) && record->node == passed.items[i - 1].node;
        if (!repeated && record->node != (size_t)-1) {
            struct vendor_records mine = lib_calls(&calls, record->lib);
            passed_findings(model, &bfs, record->node, &mine);
        }
    }
}

static struct json_value *callback_names(struct structure_model *model, const struct vendor_record *items, size_t count)
{
    struct text *names = arena_allocate(model->arena, (count + 1) * sizeof *names);
    size_t unique = 0;
    for (size_t i = 0; i < count; i++) {
        if ((i == 0 || items[i].node != items[i - 1].node) && items[i].node != (size_t)-1) {
            names[unique++] = model->nodes[items[i].node].func->name;
        }
    }
    text_sort(names, unique);
    struct json_value *list = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < unique; i++) {
        json_append(model->arena, list, json_string(model->arena, names[i]));
    }
    return list;
}

struct json_value *structure_library_callbacks(struct structure_model *model)
{
    struct vendor_records calls = {NULL, 0, 0};
    struct vendor_records passed = {NULL, 0, 0};
    collect_vendor(model, &calls, &passed);
    struct json_value *libraries = json_new(model->arena, JSON_OBJECT);
    size_t start = 0;
    while (start < passed.count) {
        size_t end = start + 1;
        while (end < passed.count && text_equal(passed.items[end].lib, passed.items[start].lib)) {
            end++;
        }
        json_put(model->arena, libraries, passed.items[start].lib, callback_names(model, passed.items + start, end - start));
        start = end;
    }
    return libraries;
}
