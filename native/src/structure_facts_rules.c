#include "structure_decide.h"

#include "text_set.h"

#include <stdlib.h>
#include <string.h>

enum fact_group { GROUP_POINTER, GROUP_INTEGER, GROUP_UNION, GROUP_EFFECT, GROUP_CHAR, GROUP_EXTENSION, GROUP_MACRO };

struct fact_row {
    const struct structure *owner;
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
    const struct structure_set *set;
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

static void add_fact(struct fact_rows *rows, const struct structure *structure, const struct structure_fact *fact)
{
    struct fact_row row = {structure, fact->file, fact->line, {{"", 0}, {"", 0}, {"", 0}}};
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
    } else if (rows->group == GROUP_EXTENSION) {
        row.extra[0] = fact->kind;
    } else if (rows->group == GROUP_MACRO) {
        row.extra[0] = fact->name;
    }
    add_row(rows, row);
}

static const struct structure_facts *unit_facts(const struct structure_unit *unit, enum fact_group group)
{
    if (group == GROUP_POINTER) {
        return &unit->pointer_casts;
    }
    if (group == GROUP_EXTENSION || group == GROUP_MACRO) {
        return group == GROUP_EXTENSION ? &unit->extensions : &unit->macro_uses;
    }
    return group == GROUP_INTEGER ? &unit->int_casts : group == GROUP_UNION ? &unit->unions : NULL;
}

static const struct structure_facts *function_facts(const struct structure_function *func, enum fact_group group)
{
    const struct structure_facts *all[] = {&func->pointer_casts, &func->int_casts, &func->unions, &func->side_effects, &func->plain_chars,
                                                &func->extensions, NULL};
    return all[group];
}

static void add_facts(struct fact_rows *rows, const struct structure *structure, const struct structure_facts *facts)
{
    bool exempt = rows->group == GROUP_POINTER && text_equal(structure->label, rows->policy->cast_module);
    for (size_t i = 0; facts != NULL && !exempt && i < facts->count; i++) {
        add_fact(rows, structure, &facts->items[i]);
    }
}

static void add_unit(struct fact_rows *rows, const struct structure *structure, const struct structure_unit *unit)
{
    add_facts(rows, structure, unit_facts(unit, rows->group));
    for (size_t j = 0; j < unit->function_count; j++) {
        add_facts(rows, structure, function_facts(&unit->functions[j], rows->group));
    }
}

static void collect_exempt(struct fact_rows *rows)
{
    for (size_t i = 0; rows->group >= GROUP_EXTENSION && i < rows->set->count; i++) {
        const struct structure *structure = &rows->set->items[i];
        for (size_t j = 0; structure_is_exempt(structure) && j < structure->unit_count; j++) {
            add_unit(rows, structure, &structure->units[j]);
        }
    }
}

static void collect(struct structure_model *model, struct fact_rows *rows)
{
    for (size_t i = 0; i < model->unit_count; i++) {
        add_unit(rows, model->graded[model->units[i].module], model->units[i].unit);
    }
    collect_exempt(rows);
}

static int compare_rows(const void *left, const void *right)
{
    const struct fact_row *first = left;
    const struct fact_row *second = right;
    int order = text_compare(first->owner->label, second->owner->label);
    order = order != 0 ? order : text_compare(first->file, second->file);
    order = order != 0 ? order : structure_line_compare(first->line, second->line);
    for (size_t i = 0; order == 0 && i < 3; i++) {
        order = text_compare(first->extra[i], second->extra[i]);
    }
    return order;
}

static void emit(struct structure_model *model, const struct fact_rows *rows, const struct fact_row *row)
{
    static const char *const rules[] = {"pointer-cast", "unchecked-narrowing-cast", NULL, NULL, "plain-char-arithmetic", "language-extension",
                                        "reserved-macro-use"};
    const char *rule = rules[rows->group] != NULL ? rules[rows->group] : row->extra[0].bytes;
    struct json_value *finding = structure_finding(model, rule, SEVERITY_ERROR);
    structure_put(model, finding, "module", row->owner->label);
    structure_put(model, finding, "file", row->file);
    structure_put_value(model, finding, "line", row->line);
    if (rows->group == GROUP_POINTER || rows->group == GROUP_INTEGER) {
        structure_put(model, finding, "cast", row->extra[0]);
        structure_put(model, finding, "source", row->extra[1]);
        structure_put(model, finding, "target", row->extra[2]);
    } else if (rows->group == GROUP_EXTENSION) {
        structure_put(model, finding, "kind", row->extra[0]);
    } else if (rows->group == GROUP_MACRO) {
        structure_put(model, finding, "name", row->extra[0]);
    }
}

static void group_findings(struct structure_model *model, enum fact_group group, const struct structure_set *set,
                           const struct structure_policy *policy)
{
    struct fact_rows rows = {model->arena, NULL, 0, 0, group, policy, set};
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

void structure_fact_findings(struct structure_model *model, const struct structure_set *set, const struct structure_policy *policy)
{
    for (int group = GROUP_POINTER; group <= GROUP_MACRO; group++) {
        group_findings(model, (enum fact_group)group, set, policy);
    }
}
