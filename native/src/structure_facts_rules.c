#include "structure_decide.h"

#include "text_set.h"

#include <stdlib.h>
#include <string.h>

enum fact_group { GROUP_POINTER, GROUP_INTEGER, GROUP_UNION, GROUP_EFFECT, GROUP_CHAR, GROUP_LITERAL };

struct fact_row {
    size_t module;
    struct text file;
    struct json_value *line;
    struct text extra[3];
};

struct fact_rows {
    struct arena *arena;
    struct fact_row *items;
    size_t count;
    size_t capacity;
    enum fact_group group;
    const struct structure_policy *policy;
};

static void add_row(struct fact_rows *rows, struct fact_row row)
{
    if (rows->count == rows->capacity) {
        size_t capacity = rows->capacity * 2 + 16;
        struct fact_row *items = arena_allocate(rows->arena, capacity * sizeof *items);
        if (rows->count > 0) {
            memcpy(items, rows->items, rows->count * sizeof *items);
        }
        rows->items = items;
        rows->capacity = capacity;
    }
    rows->items[rows->count++] = row;
}

static const char *union_rule(const struct fact_rows *rows, const struct structure *structure, const struct structure_fact *fact)
{
    if (!text_set_has(&rows->policy->allow_unions, structure->label)) {
        return "union-not-allowed";
    }
    return fact->flag ? NULL : "untagged-union";
}

static void add_fact(struct fact_rows *rows, size_t module, const struct structure *structure, const struct structure_fact *fact)
{
    struct fact_row row = {module, fact->file, fact->line, {{"", 0}, {"", 0}, {"", 0}}};
    if (rows->group == GROUP_POINTER || rows->group == GROUP_INTEGER) {
        row.extra[0] = fact->kind;
        row.extra[1] = fact->from;
        row.extra[2] = fact->target;
    } else if (rows->group == GROUP_UNION) {
        const char *rule = union_rule(rows, structure, fact);
        if (rule == NULL) {
            return;
        }
        row.extra[0] = text_of(rule);
    } else if (rows->group == GROUP_EFFECT) {
        row.extra[0] = text_of(text_is(fact->kind, "multiple") ? "multiple-side-effects" : "side-effect-in-condition");
    } else if (rows->group == GROUP_LITERAL) {
        row.extra[0] = fact->name;
    }
    add_row(rows, row);
}

static bool under_tests(struct text path)
{
    struct text directory = text_of("tests/");
    for (size_t i = 0; i + directory.length <= path.length; i++) {
        struct text rest = {path.bytes + i, path.length - i};
        if ((i == 0 || path.bytes[i - 1] == '/') && text_starts_with(rest, directory)) {
            return true;
        }
    }
    return false;
}

static bool is_fixture(const struct structure *structure)
{
    for (size_t i = 0; i < structure->unit_count; i++) {
        if (!under_tests(structure->units[i].src)) {
            return false;
        }
    }
    return structure->unit_count > 0 && text_is(structure->kind, "c_library");
}

static const struct structure_facts *unit_facts(const struct structure_unit *unit, const struct structure *structure, enum fact_group group)
{
    if (group == GROUP_POINTER) {
        return &unit->pointer_casts;
    }
    if (group == GROUP_LITERAL) {
        return is_fixture(structure) ? NULL : &unit->magic_literals;
    }
    return group == GROUP_INTEGER ? &unit->int_casts : group == GROUP_UNION ? &unit->unions : NULL;
}

static const struct structure_facts *function_facts(const struct structure_function *func, enum fact_group group)
{
    const struct structure_facts *all[] = {&func->pointer_casts, &func->int_casts, &func->unions, &func->side_effects, &func->plain_chars, NULL};
    return all[group];
}

static void add_facts(struct fact_rows *rows, size_t module, const struct structure *structure, const struct structure_facts *facts)
{
    bool exempt = rows->group == GROUP_POINTER && text_equal(structure->label, rows->policy->cast_module);
    for (size_t i = 0; facts != NULL && !exempt && i < facts->count; i++) {
        add_fact(rows, module, structure, &facts->items[i]);
    }
}

static void collect(struct structure_model *model, struct fact_rows *rows)
{
    for (size_t i = 0; i < model->unit_count; i++) {
        const struct structure_unit *unit = model->units[i].unit;
        const struct structure *structure = model->graded[model->units[i].module];
        add_facts(rows, model->units[i].module, structure, unit_facts(unit, structure, rows->group));
        for (size_t j = 0; j < unit->function_count; j++) {
            add_facts(rows, model->units[i].module, structure, function_facts(&unit->functions[j], rows->group));
        }
    }
}

static int compare_rows(const void *left, const void *right)
{
    const struct fact_row *first = left;
    const struct fact_row *second = right;
    int order = (first->module > second->module) - (first->module < second->module);
    order = order != 0 ? order : text_compare(first->file, second->file);
    order = order != 0 ? order : structure_line_compare(first->line, second->line);
    for (size_t i = 0; order == 0 && i < 3; i++) {
        order = text_compare(first->extra[i], second->extra[i]);
    }
    return order;
}

static void emit(struct structure_model *model, const struct fact_rows *rows, const struct fact_row *row)
{
    static const char *const rules[] = {"pointer-cast", "unchecked-narrowing-cast", NULL, NULL, "plain-char-arithmetic", "magic-literal"};
    const char *rule = rules[rows->group] != NULL ? rules[rows->group] : row->extra[0].bytes;
    struct json_value *finding = structure_finding(model, rule, SEVERITY_ERROR);
    structure_put(model, finding, "module", model->graded[row->module]->label);
    structure_put(model, finding, "file", row->file);
    structure_put_value(model, finding, "line", row->line);
    if (rows->group == GROUP_POINTER || rows->group == GROUP_INTEGER) {
        structure_put(model, finding, "cast", row->extra[0]);
        structure_put(model, finding, "source", row->extra[1]);
        structure_put(model, finding, "target", row->extra[2]);
    }
    if (rows->group == GROUP_LITERAL) {
        structure_put(model, finding, "value", row->extra[0]);
    }
}

static void group_findings(struct structure_model *model, enum fact_group group, const struct structure_policy *policy)
{
    struct fact_rows rows = {model->arena, NULL, 0, 0, group, policy};
    collect(model, &rows);
    if (rows.count == 0) {
        return;
    }
    qsort(rows.items, rows.count, sizeof *rows.items, compare_rows);
    for (size_t i = 0; i < rows.count; i++) {
        if (i == 0 || compare_rows(&rows.items[i - 1], &rows.items[i]) != 0) {
            emit(model, &rows, &rows.items[i]);
        }
    }
}

void structure_fact_findings(struct structure_model *model, const struct structure_policy *policy)
{
    for (int group = GROUP_POINTER; group <= GROUP_LITERAL; group++) {
        group_findings(model, (enum fact_group)group, policy);
    }
}
