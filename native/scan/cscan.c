#include "arguments.h"
#include "gate_headers.h"
#include "json_write.h"
#include "labels.h"
#include "object_symbols.h"
#include "pytext.h"
#include "text_set.h"
#include "tool.h"
#include "unit_facts.h"

#include <stdlib.h>
#include <string.h>

enum cscan_option {
    LABEL,
    KIND,
    DEPENDENCY,
    SYMBOL_LISTER,
    SYSTEM_ROOT,
    VENDOR_MARKER,
    GATE_MARKER,
    GATE_HEADER,
    RESERVED_PREFIXES,
    SYSTEM_LIBRARY,
    UNIT,
    INERT,
    GATE_CELL,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    OUTPUT,
    OPTION_COUNT
};

enum { UNIT_VALUES = 3, INERT_VALUES = 2 };

static const struct option option_table[OPTION_COUNT] = {
    [LABEL] = {"--label", 1, true, {NULL, 0, 0}},
    [KIND] = {"--kind", 1, true, {NULL, 0, 0}},
    [DEPENDENCY] = {"--dep", 1, false, {NULL, 0, 0}},
    [SYMBOL_LISTER] = {"--nm", 1, true, {NULL, 0, 0}},
    [SYSTEM_ROOT] = {"--system-root", 1, false, {NULL, 0, 0}},
    [VENDOR_MARKER] = {"--vendor-marker", 1, false, {NULL, 0, 0}},
    [GATE_MARKER] = {"--gate-marker", 1, false, {NULL, 0, 0}},
    [GATE_HEADER] = {"--gate-header", 1, false, {NULL, 0, 0}},
    [RESERVED_PREFIXES] = {"--reserved-prefixes", 1, false, {NULL, 0, 0}},
    [SYSTEM_LIBRARY] = {"--system-lib", 1, false, {NULL, 0, 0}},
    [UNIT] = {"--unit", UNIT_VALUES, false, {NULL, 0, 0}},
    [INERT] = {"--inert", INERT_VALUES, false, {NULL, 0, 0}},
    [GATE_CELL] = {"--gate-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

struct cscan {
    struct work work;
    struct option options[OPTION_COUNT];
    struct file_request request;
    struct file_rules rules;
    struct names names;
    struct names header_names;
    struct gate_headers gate_headers;
    struct list prefixes;
    struct entered_names entered;
    struct list units;
};

struct scanned_unit {
    struct text name;
    const char *preprocessed;
    const char *object;
    const char *inert;
    size_t index;
    struct text json;
};

static const char *inert_of(const struct cscan *scan, struct text name)
{
    const struct list *values = &scan->options[INERT].values;
    for (size_t i = values->count; i > 0; i -= INERT_VALUES) {
        if (text_equal(list_text(values, i - INERT_VALUES), name)) {
            return list_text(values, i - INERT_VALUES + 1).bytes;
        }
    }
    return NULL;
}

static void list_units(struct cscan *scan)
{
    const struct list *values = &scan->options[UNIT].values;
    for (size_t i = 0; i < values->count; i += UNIT_VALUES) {
        struct scanned_unit *unit = list_add(scan->work.arena, &scan->units, sizeof *unit);
        unit->name = list_text(values, i);
        unit->preprocessed = list_text(values, i + 1).bytes;
        unit->object = list_text(values, i + 2).bytes;
        unit->inert = inert_of(scan, unit->name);
        unit->index = i;
    }
}

static struct text_set names_at(struct arena *arena, const struct list *values, size_t step)
{
    struct text *names = arena_allocate(arena, (values->count + 1) * sizeof *names);
    struct text_set set;
    size_t count = 0;
    for (size_t i = 0; i < values->count; i += step) {
        names[count++] = list_text(values, i);
    }
    text_set_build(arena, names, count, &set);
    return set;
}

static bool check_inert_units(const struct cscan *scan)
{
    struct arena *arena = scan->work.arena;
    struct text_set units = names_at(arena, &scan->options[UNIT].values, UNIT_VALUES);
    struct text_set inert = names_at(arena, &scan->options[INERT].values, INERT_VALUES);
    struct text_set stray = text_set_minus(arena, &inert, &units);
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "cscan: --inert names no --unit: ");
    for (size_t i = 0; i < stray.count; i++) {
        buffer_add_string(&message, i == 0 ? "" : ", ");
        buffer_add_text(&message, stray.items[i]);
    }
    return stray.count == 0 || work_fail(scan->work, "SystemExit", &message);
}

static void fill_request(struct cscan *scan)
{
    const struct option *options = scan->options;
    struct file_request request = {
        options[SYSTEM_ROOT].values,         options[VENDOR_MARKER].values,        options[GATE_MARKER].values,
        option_string(&options[PRODUCT_CELL]), option_string(&options[PRODUCT_ROOT]), option_string(&options[OUTPUT]),
    };
    scan->request = request;
}

static bool open_scan(struct cscan *scan)
{
    const char *prefixes = option_string(&scan->options[RESERVED_PREFIXES]);
    fill_request(scan);
    list_units(scan);
    names_open(&scan->names, scan->work.arena);
    names_open(&scan->header_names, scan->work.arena);
    scan->entered.work = scan->work;
    scan->entered.names = &scan->header_names;
    if (!check_inert_units(scan)) {
        return false;
    }
    if (!file_rules_open(scan->work, &scan->request, &scan->rules)) {
        return tool_exit_with(scan->work, "cscan: ");
    }
    if (!gate_headers_read(scan->work, &scan->names, &scan->options[GATE_HEADER].values, &scan->gate_headers)) {
        return false;
    }
    bool has_prefixes = prefixes != NULL && prefixes[0] != '\0';
    return !has_prefixes || reserved_prefixes_read(scan->work, prefixes, &scan->prefixes);
}

static bool put_symbols(struct work work, const struct object_file *object, struct json_value *unit)
{
    struct object_symbols symbols;
    if (!object_symbols_read(work, object, &symbols) || !object_mutable_read(work, object, &symbols)) {
        return false;
    }
    struct json_value *data = object_data_read(work, object);
    if (data == NULL) {
        return false;
    }
    json_put_literal(work.arena, unit, "defined", text_set_json(work.arena, &symbols.defined));
    json_put_literal(work.arena, unit, "weak", text_set_json(work.arena, &symbols.weak));
    json_put_literal(work.arena, unit, "undefined", text_set_json(work.arena, &symbols.undefined));
    json_put_literal(work.arena, unit, "mutable", text_set_json(work.arena, &symbols.mutable));
    json_put_literal(work.arena, unit, "data", data);
    return true;
}

static bool write_unit(struct cscan *scan, struct work work, struct scanned_unit *unit, struct collector *collectors)
{
    struct json_value *document = json_new(work.arena, JSON_OBJECT);
    struct object_file object = {"cscan", option_string(&scan->options[SYMBOL_LISTER]), unit->object};
    struct macro_rules rules = {&scan->gate_headers, &scan->prefixes, &scan->entered, unit->inert == NULL ? NULL : &collectors[1]};
    struct text bytes;
    json_put_literal(work.arena, document, "name", json_string(work.arena, unit->name));
    if (!collector_scan_file(&collectors[0], unit->preprocessed) || !put_symbols(work, &object, document) ||
        !unit_facts_add(&collectors[0], &rules, document) ||
        !json_canonical_bytes(work.arena, document, &bytes, work.failure)) {
        return false;
    }
    unit->json.bytes = arena_copy(scan->work.arena, bytes.bytes, bytes.length - 1);
    unit->json.length = bytes.length - 1;
    return true;
}

static bool scan_unit(struct cscan *scan, struct scanned_unit *unit)
{
    struct arena arena;
    struct names names;
    struct collector *collectors;
    arena_open(&arena);
    struct work work = {&arena, scan->work.failure};
    names_copy(&names, &scan->names, &arena);
    collectors = arena_allocate(&arena, 2 * sizeof *collectors);
    collector_open(&collectors[0], work, &names, &scan->rules);
    collector_open(&collectors[1], work, &names, &scan->rules);
    bool scanned = file_rules_open_product(scan->work, &scan->request, &scan->rules) &&
                   (unit->inert == NULL || collector_scan_file(&collectors[1], unit->inert)) &&
                   write_unit(scan, work, unit, collectors);
    if (!scanned) {
        tool_keep_failure(scan->work.arena, scan->work.failure);
    }
    arena_close(&arena);
    return scanned;
}

static int compare_units(const void *left, const void *right)
{
    const struct scanned_unit *first = left;
    const struct scanned_unit *second = right;
    int order = text_compare(first->name, second->name);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static bool scan_units(struct cscan *scan)
{
    struct scanned_unit *units = scan->units.items;
    for (size_t i = 0; i < scan->units.count; i++) {
        if (!scan_unit(scan, &units[i])) {
            return tool_exit_with(scan->work, "cscan: ");
        }
    }
    if (scan->units.count > 1) {
        qsort(units, scan->units.count, sizeof *units, compare_units);
    }
    return true;
}

static struct json_value *dependencies_json(const struct cscan *scan, const struct label_cells *cells)
{
    const struct list *values = &scan->options[DEPENDENCY].values;
    struct arena *arena = scan->work.arena;
    struct text *labels = arena_allocate(arena, (values->count + 1) * sizeof *labels);
    struct text_set set;
    for (size_t i = 0; i < values->count; i++) {
        labels[i] = label_bind(arena, list_text(values, i), cells);
    }
    text_set_build(arena, labels, values->count, &set);
    return text_set_json(arena, &set);
}

static struct json_value *module_json(const struct cscan *scan)
{
    struct arena *arena = scan->work.arena;
    const struct option *options = scan->options;
    struct label_cells cells = {text_of(option_string(&options[GATE_CELL])), text_of(option_string(&options[PRODUCT_CELL]))};
    struct text_set libraries = names_at(arena, &options[SYSTEM_LIBRARY].values, 1);
    struct json_value *document = json_new(arena, JSON_OBJECT);
    struct text label = label_bind(arena, text_of(option_string(&options[LABEL])), &cells);
    json_put_literal(arena, document, "deps", dependencies_json(scan, &cells));
    json_put_literal(arena, document, "kind", json_literal(arena, option_string(&options[KIND])));
    json_put_literal(arena, document, "label", json_string(arena, label));
    json_put_literal(arena, document, "schema", json_integer(arena, 1));
    json_put_literal(arena, document, "system_libs", text_set_json(arena, &libraries));
    return document;
}

static bool write_facts(const struct cscan *scan)
{
    struct text module;
    const struct scanned_unit *units = scan->units.items;
    struct buffer out;
    if (!json_canonical_bytes(scan->work.arena, module_json(scan), &module, scan->work.failure)) {
        return false;
    }
    buffer_start(&out, scan->work.arena);
    buffer_add(&out, module.bytes, module.length - 2);
    buffer_add_string(&out, ",\"units\":[");
    for (size_t i = 0; i < scan->units.count; i++) {
        buffer_add_string(&out, i == 0 ? "" : ",");
        buffer_add_text(&out, units[i].json);
    }
    buffer_add_string(&out, "]}\n");
    return tool_write_output(scan->work, option_string(&scan->options[OUTPUT]), buffer_text(&out));
}

enum tool_exit cscan_main(struct work work, int argument_count, char **arguments)
{
    struct cscan *scan = arena_allocate(work.arena, sizeof *scan);
    memset(scan, 0, sizeof *scan);
    memcpy(scan->options, option_table, sizeof option_table);
    scan->work = work;
    struct argument_parser parser = {"cscan", scan->options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && open_scan(scan) && scan_units(scan) && write_facts(scan);
    return done ? TOOL_DONE : tool_report(work.failure);
}
