#include "structure_decide.h"

#include "buffer.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

struct declared {
    size_t module;
    const struct structure_fact *decl;
    struct text folded;
};

struct candidate {
    size_t module;
    struct text name;
    const char *rule;
    size_t order;
    const struct structure_fact *decl;
    struct text clash;
};

static int compare_declared(const void *left, const void *right)
{
    const struct declared *first = left;
    const struct declared *second = right;
    const struct structure_fact *one = first->decl;
    const struct structure_fact *two = second->decl;
    int order = (first->module > second->module) - (first->module < second->module);
    order = order != 0 ? order : text_compare(one->file, two->file);
    order = order != 0 ? order : structure_line_compare(one->line, two->line);
    order = order != 0 ? order : text_compare(one->name, two->name);
    order = order != 0 ? order : text_compare(one->kind, two->kind);
    order = order != 0 ? order : text_compare(one->scope, two->scope);
    order = order != 0 ? order : text_compare(one->linkage, two->linkage);
    return order != 0 ? order : (one->flag > two->flag) - (one->flag < two->flag);
}

static bool is_external(const struct structure_fact *decl)
{
    return text_is(decl->linkage, "external") && (text_is(decl->kind, "function") || text_is(decl->kind, "object"));
}

static bool future_name(struct text name)
{
    static const char *const prefixes[] = {"str", "mem", "is", "to"};
    const char *bytes = name.bytes;
    if (name.length >= 2 && bytes[0] == 'E') {
        return (bytes[1] >= '0' && bytes[1] <= '9') || (bytes[1] >= 'A' && bytes[1] <= 'Z');
    }
    for (size_t i = 0; i < 4; i++) {
        size_t length = strlen(prefixes[i]);
        if (name.length > length && memcmp(bytes, prefixes[i], length) == 0) {
            return bytes[length] >= 'a' && bytes[length] <= 'z';
        }
    }
    return false;
}

static bool underscore_reserved(const struct structure_fact *decl)
{
    struct text name = decl->name;
    size_t length = 1;
    if (name.length < 1 || name.bytes[0] != '_') {
        return false;
    }
    if (name.length >= 2 && (name.bytes[1] == '_' || unicode_is_upper(utf8_decode(name, 1, &length)))) {
        return true;
    }
    return text_is(decl->scope, "file") || text_is(decl->linkage, "external");
}

static bool reserved_name(const struct structure_fact *decl)
{
    return underscore_reserved(decl) || (is_external(decl) && decl->flag && future_name(decl->name));
}

static struct text folded_prefix(struct arena *arena, struct text name)
{
    struct code_points points = {arena_allocate(arena, 32 * sizeof(unsigned long)), 0};
    size_t offset = 0;
    while (offset < name.length && points.count < 31) {
        size_t length = 1;
        points.items[points.count++] = utf8_decode(name, offset, &length);
        offset += length;
    }
    struct code_points lowered = unicode_lower(arena, points);
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < lowered.count; i++) {
        buffer_add_code_point(&out, lowered.items[i]);
    }
    return buffer_text(&out);
}

static size_t collect(struct structure_model *model, struct declared **found)
{
    size_t total = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        total += model->units[i].unit->names.count;
    }
    *found = arena_allocate(model->arena, (total + 1) * sizeof **found);
    size_t count = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        const struct structure_facts *names = &model->units[i].unit->names;
        for (size_t j = 0; j < names->count; j++) {
            (*found)[count].module = model->units[i].module;
            (*found)[count].decl = &names->items[j];
            (*found)[count++].folded = text_of("");
        }
    }
    return count;
}

static int compare_folded(const void *left, const void *right)
{
    const struct declared *first = *(const struct declared *const *)left;
    const struct declared *second = *(const struct declared *const *)right;
    int order = text_compare(first->folded, second->folded);
    return order != 0 ? order : text_compare(first->decl->name, second->decl->name);
}

static void clash_group(struct declared **items, size_t count, struct text *clashes, const struct declared *base)
{
    struct text smallest = items[0]->decl->name;
    struct text second = {NULL, 0};
    for (size_t i = 1; i < count && second.bytes == NULL; i++) {
        second = text_equal(items[i]->decl->name, smallest) ? second : items[i]->decl->name;
    }
    for (size_t i = 0; second.bytes != NULL && i < count; i++) {
        clashes[items[i] - base] = text_equal(items[i]->decl->name, smallest) ? second : smallest;
    }
}

static size_t group_end(struct declared *const *external, size_t count, size_t start)
{
    size_t end = start + 1;
    while (end < count && text_equal(external[end]->folded, external[start]->folded)) {
        end++;
    }
    return end;
}

static struct text *find_clashes(struct structure_model *model, struct declared *decls, size_t count)
{
    struct text *clashes = arena_allocate(model->arena, (count + 1) * sizeof *clashes);
    struct declared **external = arena_allocate(model->arena, (count + 1) * sizeof *external);
    size_t external_count = 0;
    size_t start = 0;
    memset(clashes, 0, (count + 1) * sizeof *clashes);
    for (size_t i = 0; i < count; i++) {
        if (is_external(decls[i].decl)) {
            decls[i].folded = folded_prefix(model->arena, decls[i].decl->name);
            external[external_count++] = &decls[i];
        }
    }
    qsort(external, external_count, sizeof *external, compare_folded);
    while (start < external_count) {
        size_t end = group_end(external, external_count, start);
        clash_group(external + start, end - start, clashes, decls);
        start = end;
    }
    return clashes;
}

static int compare_candidates(const void *left, const void *right)
{
    const struct candidate *first = left;
    const struct candidate *second = right;
    int order = (first->module > second->module) - (first->module < second->module);
    order = order != 0 ? order : text_compare(first->name, second->name);
    order = order != 0 ? order : strcmp(first->rule, second->rule);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static void emit(struct structure_model *model, const struct candidate *candidate)
{
    struct json_value *finding = structure_finding(model, candidate->rule, SEVERITY_ERROR);
    structure_put(model, finding, "module", model->graded[candidate->module]->label);
    structure_put(model, finding, "file", candidate->decl->file);
    structure_put_value(model, finding, "line", candidate->decl->line);
    structure_put(model, finding, "name", candidate->decl->name);
    if (candidate->clash.bytes != NULL) {
        structure_put(model, finding, "clashes", candidate->clash);
    }
}

static size_t candidates_of(const struct declared *decls, size_t count, const struct text *clashes, struct candidate *found)
{
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        const struct structure_fact *decl = decls[i].decl;
        struct candidate reserved = {decls[i].module, decl->name, "reserved-identifier", i, decl, {NULL, 0}};
        struct candidate collision = {decls[i].module, decl->name, "identifier-collision", i, decl, clashes[i]};
        if (reserved_name(decl)) {
            found[total++] = reserved;
        }
        if (clashes[i].bytes != NULL) {
            found[total++] = collision;
        }
    }
    return total;
}

void structure_name_findings(struct structure_model *model)
{
    struct declared *decls = NULL;
    size_t count = collect(model, &decls);
    qsort(decls, count, sizeof *decls, compare_declared);
    size_t unique = 0;
    for (size_t i = 0; i < count; i++) {
        if (unique == 0 || compare_declared(&decls[unique - 1], &decls[i]) != 0) {
            decls[unique++] = decls[i];
        }
    }
    struct text *clashes = find_clashes(model, decls, unique);
    struct candidate *found = arena_allocate(model->arena, (2 * unique + 1) * sizeof *found);
    size_t total = candidates_of(decls, unique, clashes, found);
    qsort(found, total, sizeof *found, compare_candidates);
    for (size_t i = 0; i < total; i++) {
        if (i == 0 || found[i - 1].module != found[i].module ||
            !text_equal(found[i - 1].name, found[i].name) || strcmp(found[i - 1].rule, found[i].rule) != 0) {
            emit(model, &found[i]);
        }
    }
}
