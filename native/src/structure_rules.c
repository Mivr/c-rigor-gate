#include "structure_model.h"
#include "structure_types.h"

#include "buffer.h"
#include "json_write.h"
#include "pycheck.h"

int structure_line_compare(const struct json_value *left, const struct json_value *right)
{
    return json_integer_compare(left, right);
}

struct text structure_where(struct arena *arena, struct text file, const struct json_value *line)
{
    struct buffer where;
    buffer_start(&where, arena);
    buffer_add_text(&where, file);
    buffer_add_byte(&where, ':');
    json_add_integer(&where, line);
    return buffer_text(&where);
}

struct json_value *structure_finding(struct structure_model *model, const char *rule, enum severity severity)
{
    return judge_finding(model->context, rule, severity);
}

void structure_put(struct structure_model *model, struct json_value *finding, const char *key, struct text value)
{
    json_put_literal(model->arena, finding, key, json_string(model->arena, value));
}

void structure_put_value(struct structure_model *model, struct json_value *finding, const char *key, struct json_value *value)
{
    json_put_literal(model->arena, finding, key, value);
}

void structure_put_who(struct structure_model *model, struct json_value *finding, size_t node)
{
    const struct structure_node *entry = &model->nodes[node];
    structure_put(model, finding, "module", model->graded[entry->modules[0]]->label);
    structure_put(model, finding, "function", entry->func->name);
    structure_put(model, finding, "file", entry->func->file);
    structure_put_value(model, finding, "line", entry->func->line);
}

static void duplicate_finding(struct structure_model *model, size_t node)
{
    const struct structure_node *entry = &model->nodes[node];
    struct json_value *locations = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < entry->ident_count; i++) {
        struct text where = structure_where(model->arena, entry->idents[i].file, entry->idents[i].line);
        json_append(model->arena, locations, json_string(model->arena, where));
    }
    struct json_value *finding = structure_finding(model, "duplicate-definition", SEVERITY_ERROR);
    structure_put(model, finding, "function", entry->func->name);
    structure_put_value(model, finding, "locations", locations);
}

struct limit {
    const char *rule;
    long long value;
};

struct definition {
    const struct structure_function *func;
    size_t module;
};

static void put_definition(struct structure_model *model, struct json_value *finding, struct definition definition)
{
    structure_put(model, finding, "module", model->graded[definition.module]->label);
    structure_put(model, finding, "function", definition.func->name);
    structure_put(model, finding, "file", definition.func->file);
    structure_put_value(model, finding, "line", definition.func->line);
}

static void over(struct structure_model *model, struct definition definition, struct limit limit, struct json_value *value)
{
    struct json_value *bound = json_integer(model->arena, limit.value);
    if (json_integer_compare(value, bound) <= 0) {
        return;
    }
    struct json_value *finding = structure_finding(model, limit.rule, SEVERITY_ERROR);
    structure_put_value(model, finding, "value", value);
    structure_put_value(model, finding, "limit", bound);
    put_definition(model, finding, definition);
}

static void plain_finding(struct structure_model *model, struct definition definition, const char *rule)
{
    put_definition(model, structure_finding(model, rule, SEVERITY_ERROR), definition);
}

static void function_findings(struct structure_model *model, struct definition definition)
{
    const struct structure_function *func = definition.func;
    if (func->split) {
        plain_finding(model, definition, "split-function-body");
    } else {
        over(model, definition, (struct limit){"function-length", 20}, func->body_lines);
    }
    over(model, definition, (struct limit){"parameter-count", 4}, func->params);
    over(model, definition, (struct limit){"nesting-depth", 3}, func->nesting);
    over(model, definition, (struct limit){"cyclomatic-complexity", 10}, func->cyclomatic);
    over(model, definition, (struct limit){"statement-count", 20}, func->statements);
    if (func->macro) {
        plain_finding(model, definition, "macro-defined-function");
    }
}

static bool variadic_finding(struct structure_model *model, struct definition definition)
{
    const struct structure_function *func = definition.func;
    bool variadic = false;
    if (func->type == NULL || !structure_type_variadic(model, *func->type, &variadic)) {
        return func->type == NULL;
    }
    if (variadic) {
        struct json_value *finding = structure_finding(model, "variadic-definition", SEVERITY_ERROR);
        put_definition(model, finding, definition);
        structure_put(model, finding, "type", *func->type);
    }
    return true;
}

static struct definition definition_of(const struct structure_model *model, size_t node, size_t index)
{
    const struct structure_node *entry = &model->nodes[node];
    return (struct definition){entry->defined[index], entry->defined_modules[index]};
}

bool structure_function_findings(struct structure_model *model)
{
    for (size_t i = 0; i < model->node_count; i++) {
        if (model->nodes[i].ident_count > 1) {
            duplicate_finding(model, i);
        }
        for (size_t j = 0; j < model->nodes[i].ident_count; j++) {
            function_findings(model, definition_of(model, i, j));
        }
    }
    for (size_t i = 0; i < model->node_count; i++) {
        for (size_t j = 0; j < model->nodes[i].ident_count; j++) {
            if (!variadic_finding(model, definition_of(model, i, j))) {
                return false;
            }
        }
    }
    return true;
}

static void file_over(struct structure_model *model, const struct structure_file_entry *entry, const char *rule, struct json_value *value)
{
    struct json_value *bound = json_integer(model->arena, text_is(text_of(rule), "file-length") ? 500 : 160);
    if (json_integer_compare(value, bound) <= 0) {
        return;
    }
    struct json_value *finding = structure_finding(model, rule, SEVERITY_ERROR);
    structure_put_value(model, finding, "value", value);
    structure_put_value(model, finding, "limit", bound);
    structure_put(model, finding, "module", model->graded[entry->first_module]->label);
    structure_put(model, finding, "file", entry->fact->path);
}

static void include_findings(struct structure_model *model, size_t module)
{
    const struct structure *structure = model->graded[module];
    for (size_t i = 0; i < structure->unit_count; i++) {
        const struct structure_unit *unit = &structure->units[i];
        for (size_t j = 0; j < unit->file_count; j++) {
            struct text path = unit->files[j].path;
            if (!text_equal(path, unit->src) && !text_ends_with(path, text_of(".h"))) {
                struct json_value *finding = structure_finding(model, "included-non-header", SEVERITY_ERROR);
                structure_put(model, finding, "module", structure->label);
                structure_put(model, finding, "source", unit->src);
                structure_put(model, finding, "file", path);
            }
        }
    }
}

void structure_file_findings(struct structure_model *model)
{
    for (size_t i = 0; i < model->file_count; i++) {
        file_over(model, &model->files[i], "file-length", model->files[i].fact->lines);
        file_over(model, &model->files[i], "line-length", model->files[i].fact->longest_line);
    }
    for (size_t i = 0; i < model->graded_count; i++) {
        include_findings(model, i);
    }
}
