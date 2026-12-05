#include "arguments.h"
#include "collector.h"
#include "file_io.h"
#include "json_write.h"
#include "labels.h"
#include "pytext.h"
#include "tool.h"

#include <stdlib.h>
#include <string.h>

enum modes_option {
    LABEL,
    SCANNER,
    SYSTEM_ROOT,
    VENDOR_MARKER,
    UNIT,
    GATE_CELL,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    OUTPUT,
    OPTION_COUNT
};

enum { UNIT_VALUES = 2 };

static const struct option option_table[OPTION_COUNT] = {
    [LABEL] = {"--label", 1, true, {NULL, 0, 0}},
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [SYSTEM_ROOT] = {"--system-root", 1, false, {NULL, 0, 0}},
    [VENDOR_MARKER] = {"--vendor-marker", 1, false, {NULL, 0, 0}},
    [UNIT] = {"--unit", UNIT_VALUES, false, {NULL, 0, 0}},
    [GATE_CELL] = {"--gate-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

static const char usage[] =
    "usage: facts_modes.py scan --label L --cscan cscan.py --gate-cell CELL --product-cell CELL --product-root DIR "
    "[--system-root R]... [--vendor-marker M]... --unit NAME PREPROCESSED --out F";

struct modes_unit {
    struct text name;
    struct text path;
};

struct modes_scan {
    struct work work;
    struct option options[OPTION_COUNT];
    struct file_request request;
    struct file_rules rules;
    struct names names;
    struct json_value *units;
};

static int compare_units(const void *left, const void *right)
{
    const struct modes_unit *first = left;
    const struct modes_unit *second = right;
    int order = text_compare(first->name, second->name);
    return order != 0 ? order : text_compare(first->path, second->path);
}

static struct json_value *calls_json(struct arena *arena, struct text name, struct list *calls)
{
    struct json_value *unit = json_new(arena, JSON_OBJECT);
    facts_sort(calls, FACTS_BY_NAME);
    json_put_literal(arena, unit, "name", json_string(arena, name));
    json_put_literal(arena, unit, "calls", facts_json(arena, calls, "name"));
    return unit;
}

static void keep_calls(struct names *names, const struct list *found, struct list *calls)
{
    const struct fact *items = found->items;
    for (size_t i = 0; i < found->count; i++) {
        struct fact *call = list_add(names->arena, calls, sizeof *call);
        call->name = names_spelling(names, names_add(names, items[i].name));
        call->place.file = names_spelling(names, names_add(names, items[i].place.file));
        call->place.line = items[i].place.line;
    }
}

static bool scan_unit(struct modes_scan *scan, const struct modes_unit *unit, struct list *calls)
{
    struct arena arena;
    struct names names;
    arena_open(&arena);
    struct work work = {&arena, scan->work.failure};
    names_copy(&names, &scan->names, &arena);
    struct collector *collector = arena_allocate(&arena, sizeof *collector);
    collector_open(collector, work, &names, &scan->rules);
    struct text bytes;
    bool scanned = file_read(&arena, unit->path.bytes, &bytes, scan->work.failure) &&
                   file_rules_open_product(scan->work, &scan->request, &scan->rules) &&
                   collector_scan(collector, pytext_decode(&arena, bytes));
    if (scanned) {
        keep_calls(&scan->names, &collector->calls, calls);
    } else {
        tool_keep_failure(scan->work.arena, scan->work.failure);
    }
    arena_close(&arena);
    return scanned;
}

static bool scan_units(struct modes_scan *scan)
{
    struct list units = {NULL, 0, 0};
    const struct list *values = &scan->options[UNIT].values;
    for (size_t i = 0; i < values->count; i += UNIT_VALUES) {
        struct modes_unit *unit = list_add(scan->work.arena, &units, sizeof *unit);
        unit->name = list_text(values, i);
        unit->path = list_text(values, i + 1);
    }
    if (units.count > 1) {
        qsort(units.items, units.count, sizeof(struct modes_unit), compare_units);
    }
    const struct modes_unit *sorted = units.items;
    for (size_t i = 0; i < units.count; i++) {
        struct list calls = {NULL, 0, 0};
        if (!scan_unit(scan, &sorted[i], &calls)) {
            return tool_exit_with(scan->work, "facts_modes: ");
        }
        json_append(scan->work.arena, scan->units, calls_json(scan->work.arena, sorted[i].name, &calls));
    }
    return true;
}

static bool open_scan(struct modes_scan *scan)
{
    const struct option *options = scan->options;
    struct file_request request = {
        options[SYSTEM_ROOT].values,           options[VENDOR_MARKER].values,         {NULL, 0, 0},
        option_string(&options[PRODUCT_CELL]), option_string(&options[PRODUCT_ROOT]), option_string(&options[OUTPUT]),
    };
    scan->request = request;
    scan->units = json_new(scan->work.arena, JSON_ARRAY);
    names_open(&scan->names, scan->work.arena);
    return file_rules_open(scan->work, &scan->request, &scan->rules) || tool_exit_with(scan->work, "facts_modes: ");
}

static bool write_calls(const struct modes_scan *scan)
{
    struct arena *arena = scan->work.arena;
    const struct option *options = scan->options;
    struct label_cells cells = {text_of(option_string(&options[GATE_CELL])), text_of(option_string(&options[PRODUCT_CELL]))};
    struct text label = label_bind(arena, text_of(option_string(&options[LABEL])), &cells);
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "schema", json_integer(arena, 1));
    json_put_literal(arena, document, "label", json_string(arena, label));
    json_put_literal(arena, document, "units", scan->units);
    return tool_write_json(scan->work, option_string(&options[OUTPUT]), document);
}

enum tool_exit facts_modes_main(struct work work, int argument_count, char **arguments)
{
    if (argument_count < 1 || strcmp(arguments[0], "scan") != 0) {
        work_fail_literal(work, "SystemExit", usage);
        return tool_report(work.failure);
    }
    struct modes_scan *scan = arena_allocate(work.arena, sizeof *scan);
    memset(scan, 0, sizeof *scan);
    memcpy(scan->options, option_table, sizeof option_table);
    scan->work = work;
    struct argument_parser parser = {"facts_modes scan", scan->options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count - 1, arguments + 1) && open_scan(scan) && scan_units(scan) &&
                write_calls(scan);
    return done ? TOOL_DONE : tool_report(work.failure);
}
