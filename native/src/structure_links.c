#include "structure_decide.h"

#include <stdlib.h>
#include <string.h>

struct link_row {
    size_t module;
    const struct structure_fact *fact;
    const struct structure_fact *definition;
};

struct link_rows {
    struct link_row *items;
    size_t count;
};

static int compare_places(const struct link_row *first, const struct link_row *second)
{
    int order = (first->module > second->module) - (first->module < second->module);
    order = order != 0 ? order : text_compare(first->fact->file, second->fact->file);
    order = order != 0 ? order : structure_line_compare(first->fact->line, second->fact->line);
    return order != 0 ? order : text_compare(first->fact->target, second->fact->target);
}

static int compare_links(const void *left, const void *right)
{
    const struct link_row *first = left;
    const struct link_row *second = right;
    int order = text_compare(first->fact->name, second->fact->name);
    order = order != 0 ? order : (int)second->fact->flag - (int)first->fact->flag;
    return order != 0 ? order : compare_places(first, second);
}

static int compare_found(const void *left, const void *right)
{
    const struct link_row *first = left;
    const struct link_row *second = right;
    int order = compare_places(first, second);
    order = order != 0 ? order : text_compare(first->fact->name, second->fact->name);
    order = order != 0 ? order : text_compare(first->definition->file, second->definition->file);
    return order != 0 ? order : structure_line_compare(first->definition->line, second->definition->line);
}

static struct link_rows collect(struct structure_model *model)
{
    struct link_rows rows = {NULL, 0};
    size_t total = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        total += model->units[i].unit->linked.count;
    }
    rows.items = arena_allocate(model->arena, (total + 1) * sizeof *rows.items);
    for (size_t i = 0; i < model->unit_count; i++) {
        const struct structure_facts *linked = &model->units[i].unit->linked;
        for (size_t j = 0; j < linked->count; j++) {
            rows.items[rows.count++] = (struct link_row){model->units[i].module, &linked->items[j], NULL};
        }
    }
    return rows;
}

static size_t unsized_at(struct text declared)
{
    static const char hole[] = "[ ]";
    for (size_t i = 0; i + sizeof hole - 1 <= declared.length; i++) {
        if (memcmp(declared.bytes + i, hole, sizeof hole - 1) == 0) {
            return i;
        }
    }
    return declared.length;
}

static bool completes(struct text declared, struct text defined)
{
    size_t hole = unsized_at(declared);
    size_t close = hole + 2;
    while (hole < declared.length && close < defined.length && defined.bytes[close] != ']') {
        close++;
    }
    bool sized = hole < declared.length && close < defined.length && close > hole + 2 && memcmp(declared.bytes, defined.bytes, hole + 2) == 0;
    if (!sized) {
        return false;
    }
    struct text rest = {declared.bytes + hole + 2, declared.length - hole - 2};
    return text_equal(rest, (struct text){defined.bytes + close, defined.length - close});
}

static bool agrees(const struct structure_fact *row, const struct structure_fact *definition)
{
    if (row->target.length == 0 || definition->target.length == 0) {
        return true;
    }
    bool same = text_equal(row->kind, definition->kind) && text_equal(row->target, definition->target);
    return same || (!row->flag && completes(row->target, definition->target));
}

static size_t group_end(const struct link_rows *rows, size_t start)
{
    size_t end = start + 1;
    while (end < rows->count && text_equal(rows->items[end].fact->name, rows->items[start].fact->name)) {
        end++;
    }
    return end;
}

struct link_scan {
    const struct link_rows *rows;
    const struct structure_linking *linking;
    struct link_rows found;
};

static void note(struct link_scan *scan, const struct link_row *row, const struct link_row *definition)
{
    bool together = structure_linked(scan->linking, row->module, definition->module);
    if (!together || agrees(row->fact, definition->fact)) {
        return;
    }
    if (scan->found.items != NULL) {
        scan->found.items[scan->found.count] = *row;
        scan->found.items[scan->found.count].definition = definition->fact;
    }
    scan->found.count++;
}

static void pair_up(struct link_scan *scan, size_t start, size_t end)
{
    const struct link_row *items = scan->rows->items;
    for (size_t i = start; i < end && items[i].fact->flag; i++) {
        for (size_t j = i + 1; j < end; j++) {
            if (!items[j].fact->flag) {
                note(scan, &items[j], &items[i]);
            }
        }
    }
}

static void pair_all(struct link_scan *scan)
{
    for (size_t start = 0, end = 0; start < scan->rows->count; start = end) {
        end = group_end(scan->rows, start);
        pair_up(scan, start, end);
    }
}

static struct link_rows mismatches(struct structure_model *model, const struct link_rows *rows)
{
    struct link_scan scan = {rows, structure_linking_build(model), {NULL, 0}};
    pair_all(&scan);
    scan.found.items = arena_allocate(model->arena, (scan.found.count + 1) * sizeof *scan.found.items);
    scan.found.count = 0;
    pair_all(&scan);
    return scan.found;
}

static void emit(struct structure_model *model, const struct link_row *row)
{
    struct json_value *finding = structure_finding(model, "declaration-type-mismatch", SEVERITY_ERROR);
    structure_put(model, finding, "module", model->graded[row->module]->label);
    structure_put(model, finding, "file", row->fact->file);
    structure_put_value(model, finding, "line", row->fact->line);
    structure_put(model, finding, "name", row->fact->name);
    structure_put(model, finding, "kind", row->fact->kind);
    structure_put(model, finding, "type", row->fact->target);
    structure_put(model, finding, "definition_file", row->definition->file);
    structure_put_value(model, finding, "definition_line", row->definition->line);
    structure_put(model, finding, "definition_kind", row->definition->kind);
    structure_put(model, finding, "definition_type", row->definition->target);
}

void structure_link_findings(struct structure_model *model)
{
    struct link_rows rows = collect(model);
    qsort(rows.items, rows.count, sizeof *rows.items, compare_links);
    struct link_rows found = mismatches(model, &rows);
    qsort(found.items, found.count, sizeof *found.items, compare_found);
    for (size_t i = 0; i < found.count; i++) {
        if (i == 0 || compare_found(&found.items[i - 1], &found.items[i]) != 0) {
            emit(model, &found.items[i]);
        }
    }
}
