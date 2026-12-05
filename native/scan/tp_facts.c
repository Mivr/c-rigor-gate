#include "arguments.h"
#include "labels.h"
#include "object_symbols.h"
#include "tool.h"

#include <stdlib.h>
#include <string.h>

enum library_option { LABEL, SYMBOL_LISTER, SCANNER, GATE_CELL, UNIT, OUTPUT, OPTION_COUNT };

enum { UNIT_VALUES = 2 };

static const struct option option_table[OPTION_COUNT] = {
    [LABEL] = {"--label", 1, true, {NULL, 0, 0}},
    [SYMBOL_LISTER] = {"--nm", 1, true, {NULL, 0, 0}},
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [GATE_CELL] = {"--gate-cell", 1, true, {NULL, 0, 0}},
    [UNIT] = {"--unit", UNIT_VALUES, false, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

struct library_unit {
    struct text name;
    size_t index;
    struct json_value *json;
};

static struct json_value *unit_json(struct work work, const struct object_file *object, struct text name)
{
    static const char *const empty_members[] = {"pragmas", "attributes", "identifiers", "line_directives"};
    struct object_symbols symbols;
    struct json_value *unit = json_new(work.arena, JSON_OBJECT);
    if (!object_symbols_read(work, object, &symbols)) {
        return NULL;
    }
    struct json_value *data = object_data_read(work, object);
    if (data == NULL) {
        return NULL;
    }
    json_put_literal(work.arena, unit, "name", json_string(work.arena, name));
    json_put_literal(work.arena, unit, "defined", text_set_json(work.arena, &symbols.defined));
    json_put_literal(work.arena, unit, "weak", text_set_json(work.arena, &symbols.weak));
    json_put_literal(work.arena, unit, "undefined", text_set_json(work.arena, &symbols.undefined));
    json_put_literal(work.arena, unit, "data", data);
    for (size_t i = 0; i < sizeof empty_members / sizeof empty_members[0]; i++) {
        json_put_literal(work.arena, unit, empty_members[i], json_new(work.arena, JSON_ARRAY));
    }
    return unit;
}

static int compare_units(const void *left, const void *right)
{
    const struct library_unit *first = left;
    const struct library_unit *second = right;
    int order = text_compare(first->name, second->name);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static bool read_units(struct work work, const struct option *options, struct list *units)
{
    const struct list *values = &options[UNIT].values;
    for (size_t i = 0; i < values->count; i += UNIT_VALUES) {
        struct object_file object = {"tp_facts", option_string(&options[SYMBOL_LISTER]), list_text(values, i + 1).bytes};
        struct library_unit *unit = list_add(work.arena, units, sizeof *unit);
        unit->name = list_text(values, i);
        unit->index = i;
        unit->json = unit_json(work, &object, unit->name);
        if (unit->json == NULL) {
            return false;
        }
    }
    return true;
}

static struct json_value *units_json(struct work work, const struct option *options)
{
    struct list units = {NULL, 0, 0};
    if (!read_units(work, options, &units)) {
        return NULL;
    }
    struct library_unit *sorted = units.items;
    if (units.count > 1) {
        qsort(sorted, units.count, sizeof *sorted, compare_units);
    }
    struct json_value *array = json_new(work.arena, JSON_ARRAY);
    for (size_t i = 0; i < units.count; i++) {
        json_append(work.arena, array, sorted[i].json);
    }
    return array;
}

static bool write_library(struct work work, const struct option *options)
{
    struct json_value *units = units_json(work, options);
    struct json_value *document = json_new(work.arena, JSON_OBJECT);
    struct label_cells cells = {text_of(option_string(&options[GATE_CELL])), text_of("")};
    struct text label = label_bind(work.arena, text_of(option_string(&options[LABEL])), &cells);
    if (units == NULL) {
        return false;
    }
    json_put_literal(work.arena, document, "schema", json_integer(work.arena, 1));
    json_put_literal(work.arena, document, "label", json_string(work.arena, label));
    json_put_literal(work.arena, document, "kind", json_literal(work.arena, "c_third_party"));
    json_put_literal(work.arena, document, "deps", json_new(work.arena, JSON_ARRAY));
    json_put_literal(work.arena, document, "units", units);
    return tool_write_json(work, option_string(&options[OUTPUT]), document);
}

enum tool_exit tp_facts_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"tp_facts.py", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && write_library(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
