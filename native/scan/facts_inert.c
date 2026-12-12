#define _POSIX_C_SOURCE 200809L

#include "arguments.h"
#include "collector_marker.h"
#include "file_io.h"
#include "inert_run.h"
#include "macro_shape.h"
#include "pytext.h"
#include "text_set.h"
#include "tool.h"

#include <string.h>

enum inert_option {
    SCANNER,
    SYSTEM_ROOT,
    VENDOR_MARKER,
    GATE_MARKER,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    PREPROCESSED,
    FIRST_RUN,
    OUTPUT,
    OPTION_COUNT
};

static const struct option option_table[OPTION_COUNT] = {
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [SYSTEM_ROOT] = {"--system-root", 1, false, {NULL, 0, 0}},
    [VENDOR_MARKER] = {"--vendor-marker", 1, false, {NULL, 0, 0}},
    [GATE_MARKER] = {"--gate-marker", 1, false, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [PREPROCESSED] = {"--preprocessed", 1, false, {NULL, 0, 0}},
    [FIRST_RUN] = {"--first-run", 1, false, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

struct inert_scan {
    struct work work;
    struct option options[OPTION_COUNT];
    struct file_rules rules;
    struct names names;
    struct collector collector;
    struct inert_plan plan;
};

static const char *first_run_text(const struct inert_scan *scan)
{
    const char *given = option_string(&scan->options[PREPROCESSED]);
    return given != NULL ? given : option_string(&scan->options[FIRST_RUN]);
}

static bool make_first_run(struct inert_scan *scan)
{
    const char *given = option_string(&scan->options[PREPROCESSED]);
    const char *wanted = option_string(&scan->options[FIRST_RUN]);
    if ((given == NULL) == (wanted == NULL)) {
        return work_fail_literal(scan->work, "SystemExit", "facts_inert: give either --preprocessed or --first-run");
    }
    return given != NULL || inert_first_run(scan->work, &scan->plan.command, wanted);
}

static bool scan_first_run(struct inert_scan *scan)
{
    const struct option *options = scan->options;
    struct file_request request = {
        options[SYSTEM_ROOT].values,           options[VENDOR_MARKER].values,         options[GATE_MARKER].values,
        option_string(&options[PRODUCT_CELL]), option_string(&options[PRODUCT_ROOT]), option_string(&options[OUTPUT]),
    };
    names_open(&scan->names, scan->work.arena);
    collector_open(&scan->collector, scan->work, &scan->names, &scan->rules);
    bool scanned = file_rules_open(scan->work, &request, &scan->rules) &&
                   file_rules_open_product(scan->work, &request, &scan->rules) &&
                   collector_scan_file(&scan->collector, first_run_text(scan));
    return scanned || tool_exit_with(scan->work, "facts_inert: ");
}

static struct text_set set_of(struct arena *arena, const struct list *texts)
{
    struct text_set set;
    text_set_build(arena, texts->items, texts->count, &set);
    return set;
}

static bool list_product_names(struct inert_scan *scan)
{
    struct list found = {NULL, 0, 0};
    const struct product_macro *macros = scan->collector.macros.items;
    for (size_t i = 0; i < scan->collector.macros.count; i++) {
        if (macros[i].undefines || macros[i].name == NAME_NONE || macros[i].gate) {
            continue;
        }
        if (!macro_parameters_close(macros[i].rest)) {
            return work_fail_literal(scan->work, "IndexError", "list index out of range");
        }
        if (macro_can_make_a_name(&scan->names, macros[i].rest)) {
            list_add_text(scan->work.arena, &found, names_spelling(&scan->names, macros[i].name));
        }
    }
    scan->plan.names = set_of(scan->work.arena, &found);
    return true;
}

static void list_headers(struct inert_scan *scan)
{
    struct list found = {NULL, 0, 0};
    const struct entered_header *entered = scan->collector.entered.items;
    for (size_t i = 0; i < scan->collector.entered.count; i++) {
        list_add_text(scan->work.arena, &found, entered[i].file->path);
    }
    scan->plan.headers = set_of(scan->work.arena, &found);
}

static bool find_unit_file(struct work work, const char *path, struct text *unit)
{
    struct text bytes;
    size_t start = 0;
    *unit = (struct text){NULL, 0};
    if (!file_read(work.arena, path, &bytes, work.failure)) {
        return false;
    }
    struct text text = pytext_decode(work.arena, bytes);
    while (start < text.length) {
        size_t end = text_find(text, text_of("\n"), start);
        struct line_marker marker;
        if (directive_marker(text_slice(text, start, end), &marker)) {
            *unit = marker.file;
            return true;
        }
        start = end + 1;
    }
    return true;
}

static void add_unit(struct buffer *message, struct text unit)
{
    buffer_add_text(message, unit.bytes == NULL ? text_of("None") : unit);
}

static bool check_same_unit(const struct inert_scan *scan)
{
    struct work work = scan->work;
    struct text first;
    struct text second;
    if (!find_unit_file(work, first_run_text(scan), &first) ||
        !find_unit_file(work, option_string(&scan->options[OUTPUT]), &second)) {
        return false;
    }
    if (text_equal(first, second) && (first.bytes == NULL) == (second.bytes == NULL)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "facts_inert: the second run preprocessed ");
    add_unit(&message, second);
    buffer_add_string(&message, ", the first run ");
    add_unit(&message, first);
    buffer_add_string(&message, ": the compile command is not this unit's");
    return work_fail(work, "SystemExit", &message);
}

static bool run_again(struct inert_scan *scan)
{
    const char *output = option_string(&scan->options[OUTPUT]);
    if (!list_product_names(scan)) {
        return false;
    }
    list_headers(scan);
    scan->plan.output = output;
    if (scan->plan.names.count == 0 || scan->plan.headers.count == 0) {
        return tool_write_output(scan->work, output, text_of(""));
    }
    return inert_run(scan->work, &scan->plan) && check_same_unit(scan);
}

enum tool_exit facts_inert_main(struct work work, int argument_count, char **arguments)
{
    int separator = find_separator(argument_count, arguments);
    if (separator + 1 >= argument_count) {
        work_fail_literal(work, "SystemExit", "facts_inert: no compile command after --");
        return tool_report(work.failure);
    }
    struct inert_scan *scan = arena_allocate(work.arena, sizeof *scan);
    memset(scan, 0, sizeof *scan);
    memcpy(scan->options, option_table, sizeof option_table);
    scan->work = work;
    for (int i = separator + 1; i < argument_count; i++) {
        list_add_text(work.arena, &scan->plan.command, text_of(arguments[i]));
    }
    struct argument_parser parser = {"facts_inert", scan->options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, separator, arguments) && make_first_run(scan) && scan_first_run(scan) && run_again(scan);
    return done ? TOOL_DONE : tool_report(work.failure);
}
