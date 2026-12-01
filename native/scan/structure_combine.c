#include "structure.h"

#include "fact_rows.h"
#include "file_io.h"
#include "json_read.h"
#include "labels.h"
#include "pyrepr.h"
#include "tool.h"
#include "unit_checks.h"

#include <string.h>

enum combine_option {
    SCANNER,
    GATE_CELL,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    LABEL,
    KIND,
    DEPENDENCY,
    SOURCE,
    DECLARED,
    OUTPUT,
    OPTION_COUNT
};

static const struct option option_table[OPTION_COUNT] = {
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [GATE_CELL] = {"--gate-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [LABEL] = {"--label", 1, true, {NULL, 0, 0}},
    [KIND] = {"--kind", 1, true, {NULL, 0, 0}},
    [DEPENDENCY] = {"--dep", 1, false, {NULL, 0, 0}},
    [SOURCE] = {"--src", 1, false, {NULL, 0, 0}},
    [DECLARED] = {"--declared", 1, false, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

struct combination {
    struct work work;
    const struct option *options;
    struct unit_files files;
    struct json_value *units;
    struct json_value *scanned;
};

static bool fail_unit(struct work work, const struct json_value *document)
{
    if (document->kind == JSON_OBJECT) {
        return work_fail_literal(work, "KeyError", "'src'");
    }
    return work_fail_literal(work, "TypeError", "a unit is no JSON object with a text in \"src\"");
}

static bool read_units(struct combination *combination, const struct list *paths)
{
    struct work work = combination->work;
    struct list documents = {NULL, 0, 0};
    for (size_t i = 0; i < paths->count; i++) {
        struct text contents;
        struct json_value **document = list_add(work.arena, &documents, sizeof *document);
        if (!file_read(work.arena, list_text(paths, i).bytes, &contents, work.failure) ||
            !json_parse(work.arena, contents, document, work.failure)) {
            return false;
        }
    }
    combination->units = json_new(work.arena, JSON_ARRAY);
    for (size_t i = 0; i < documents.count; i++) {
        struct json_value *const *items = documents.items;
        json_append(work.arena, combination->units, items[i]);
    }
    return true;
}

static struct json_value *sorted_texts(struct arena *arena, const struct list *texts)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    text_sort(texts->items, texts->count);
    for (size_t i = 0; i < texts->count; i++) {
        json_append(arena, array, json_string(arena, list_text(texts, i)));
    }
    return array;
}

static bool sort_units(struct combination *combination)
{
    struct arena *arena = combination->work.arena;
    struct fact_rows rows = {arena, {NULL, 0, 0}};
    struct list sources = {NULL, 0, 0};
    for (size_t i = 0; i < combination->units->count; i++) {
        struct json_value *unit = combination->units->items[i];
        const struct json_value *source = json_get_literal(unit, "src");
        if (source == NULL || source->kind != JSON_STRING) {
            return fail_unit(combination->work, unit);
        }
        struct row_key key;
        row_key_start(&key, arena);
        row_key_text(&key, source->string);
        row_key_order_ends(&key);
        fact_rows_add(&rows, &key, unit);
        list_add_text(arena, &sources, source->string);
    }
    combination->units = fact_rows_json(&rows);
    combination->scanned = sorted_texts(arena, &sources);
    return true;
}

static struct json_value *shown_sources(struct combination *combination)
{
    struct list shown = {NULL, 0, 0};
    const struct list *sources = &combination->options[SOURCE].values;
    for (size_t i = 0; i < sources->count; i++) {
        struct unit_file *file = unit_files_find(&combination->files, list_text(sources, i));
        list_add_text(combination->work.arena, &shown, unit_files_show(&combination->files, file));
    }
    return sorted_texts(combination->work.arena, &shown);
}

static bool same_texts(const struct json_value *left, const struct json_value *right)
{
    bool same = left->count == right->count;
    for (size_t i = 0; same && i < left->count; i++) {
        same = text_equal(left->items[i]->string, right->items[i]->string);
    }
    return same;
}

static bool check_sources(const struct combination *combination, const struct json_value *wanted)
{
    struct buffer message;
    if (combination->work.failure->raised || same_texts(combination->scanned, wanted)) {
        return !combination->work.failure->raised;
    }
    buffer_start(&message, combination->work.arena);
    buffer_add_string(&message, "units ");
    pyrepr_value(&message, combination->scanned);
    buffer_add_string(&message, " do not match the sources ");
    pyrepr_value(&message, wanted);
    return work_fail(combination->work, "ScanError", &message);
}

static struct json_value *bound_dependencies(const struct combination *combination, const struct label_cells *cells)
{
    struct arena *arena = combination->work.arena;
    struct list labels = {NULL, 0, 0};
    const struct list *dependencies = &combination->options[DEPENDENCY].values;
    for (size_t i = 0; i < dependencies->count; i++) {
        list_add_text(arena, &labels, label_bind(arena, list_text(dependencies, i), cells));
    }
    return sorted_texts(arena, &labels);
}

static bool write_module(struct combination *combination, struct json_value *sources)
{
    struct arena *arena = combination->work.arena;
    const struct option *options = combination->options;
    struct json_value *document = json_new(arena, JSON_OBJECT);
    struct label_cells cells = {text_of(option_string(&options[GATE_CELL])), text_of(option_string(&options[PRODUCT_CELL]))};
    struct text label = label_bind(arena, text_of(option_string(&options[LABEL])), &cells);
    json_put_literal(arena, document, "schema", json_integer(arena, 1));
    json_put_literal(arena, document, "label", json_string(arena, label));
    json_put_literal(arena, document, "kind", json_literal(arena, option_string(&options[KIND])));
    json_put_literal(arena, document, "deps", bound_dependencies(combination, &cells));
    json_put_literal(arena, document, "srcs", sources);
    json_put_literal(arena, document, "units", combination->units);
    return tool_write_json(combination->work, option_string(&options[OUTPUT]), document);
}

bool structure_combine(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    struct argument_parser parser = {"structure_scan.py combine", options, OPTION_COUNT, "units", {NULL, 0, 0}, "structure_scan.py"};
    struct combination *combination = arena_allocate(work.arena, sizeof *combination);
    struct list none = {NULL, 0, 0};
    memcpy(options, option_table, sizeof option_table);
    if (!arguments_parse(work, &parser, find_separator(argument_count, arguments), arguments)) {
        return false;
    }
    combination->work = work;
    combination->options = options;
    const struct file_request rules = {
        none, none, none, option_string(&options[PRODUCT_CELL]), option_string(&options[PRODUCT_ROOT]), option_string(&options[OUTPUT]),
    };
    if (!read_units(combination, &parser.positionals) || !structure_files_open(&combination->files, work, &rules)) {
        return false;
    }
    struct json_value *sources = shown_sources(combination);
    return !work.failure->raised && sort_units(combination) && check_sources(combination, sources) &&
           check_declared_files(&combination->files, &options[DECLARED].values) && write_module(combination, sources);
}
