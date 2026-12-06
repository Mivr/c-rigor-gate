#include "mutants_report.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_read.h"

#include <stdlib.h>
#include <string.h>

static const char *const report_keys[] = {"schema", "label", "tests", "sources", "baseline_runs", "mutants", "header_constants"};
static const char *const header_keys[] = {"objects", "constants"};

enum { HEADER_KEY_COUNT = 1 };

static bool is_json_file(const char *path, struct text name)
{
    bool suffix = name.length >= 5 && memcmp(name.bytes + name.length - 5, ".json", 5) == 0;
    return suffix && file_is_regular(path) && !path_is_link(path);
}

bool mutants_report_open(struct judge_context *context, const struct report_place *place, struct text name, struct report_file *file)
{
    struct text bytes;
    struct failure inner;
    failure_clear(&inner);
    file->path = directory_join(context->arena, place->directory, name);
    if (!is_json_file(file->path, name)) {
        return judge_error_joined(context, file->path, place->refusal, text_of(""));
    }
    if (!file_read(context->arena, file->path, &bytes, context->failure)) {
        return false;
    }
    if (json_parse(context->arena, bytes, &file->document, &inner)) {
        return true;
    }
    if (!failure_is_value_error(&inner)) {
        return failure_raise(context->failure, inner.kind, inner.message);
    }
    return judge_error_joined(context, file->path, ": not valid JSON: ", inner.message);
}

static bool read_label(const struct report_reader *reader, const struct json_value *document)
{
    const struct json_value *schema = json_get_literal(document, "schema");
    const struct json_value *label = json_get_literal(document, "label");
    if (schema->kind != JSON_INTEGER || !json_number_equals(schema, 1)) {
        return mutants_report_refuse(reader, "unsupported schema");
    }
    if (label->kind != JSON_STRING || !regex_fullmatch(&reader->patterns->label, label->string)) {
        return mutants_report_refuse_value(reader, "bad label ", label);
    }
    reader->report->label = label->string;
    return true;
}

static bool names_tests(const struct json_value *runs, const struct json_value *tests)
{
    if (runs->kind != JSON_OBJECT || runs->count != tests->count) {
        return false;
    }
    for (size_t i = 0; i < tests->count; i++) {
        if (json_get(runs, tests->items[i]->string) == NULL) {
            return false;
        }
    }
    return true;
}

static bool read_tests(const struct report_reader *reader, const struct json_value *document)
{
    struct text_set names;
    const struct json_value *tests = json_get_literal(document, "tests");
    const struct json_value *runs = json_get_literal(document, "baseline_runs");
    if (pycheck_names(reader->context->arena, tests, &reader->patterns->test_name, &names) != PYCHECK_NAMES_VALID || names.count == 0) {
        return mutants_report_refuse(reader, "tests must be a non-empty list of distinct names");
    }
    if (!names_tests(runs, tests)) {
        return mutants_report_refuse(reader, "baseline_runs must name exactly the tests");
    }
    reader->report->tests = tests;
    reader->report->baseline_runs = runs;
    for (size_t i = 0; i < runs->count; i++) {
        if (!mutants_report_run(reader, runs->members[i].value, mutants_report_part_of("baseline run"))) {
            return false;
        }
    }
    return true;
}

static bool read_header_constants(const struct report_reader *reader, const struct json_value *document)
{
    const struct json_value *header = json_get_literal(document, "header_constants");
    struct name_list keys = {header_keys, sizeof header_keys / sizeof header_keys[0]};
    reader->report->header_constants = NULL;
    if (header == NULL) {
        return true;
    }
    if (!mutants_report_exact(reader, header, keys, mutants_report_part_of("header_constants"))) {
        return false;
    }
    const struct json_value *constants = json_get_literal(header, "constants");
    if (!json_is_integer(json_get_literal(header, "objects")) || constants->kind != JSON_ARRAY) {
        return mutants_report_refuse(reader, "header_constants must give objects as a number and constants as a list");
    }
    reader->report->header_constants = constants;
    return true;
}

static bool list_header_ids(const struct report_reader *reader, struct json_value *listed)
{
    struct arena *arena = reader->context->arena;
    const struct json_value *constants = reader->report->header_constants;
    for (size_t i = 0; constants != NULL && i < constants->count; i++) {
        const struct json_value *mutants = json_get_literal(constants->items[i], "mutants");
        if (mutants == NULL || mutants->kind != JSON_ARRAY) {
            return mutants_report_refuse(reader, "a header constant has no list of mutants");
        }
        for (size_t j = 0; j < mutants->count; j++) {
            const struct json_value *identity = json_get_literal(mutants->items[j], "id");
            json_put(arena, listed, identity != NULL && identity->kind == JSON_STRING ? identity->string : text_of(""), json_new(arena, JSON_TRUE));
        }
    }
    return true;
}

static bool check_header_mutants(const struct report_reader *reader)
{
    const struct mutant_report *report = reader->report;
    struct json_value *listed = json_new(reader->context->arena, JSON_OBJECT);
    size_t found = 0;
    if (!list_header_ids(reader, listed)) {
        return false;
    }
    for (size_t i = 0; i < report->mutant_count; i++) {
        bool named = report->mutants[i].header != NULL && json_get(listed, report->mutants[i].ident) != NULL;
        found += named ? 1 : 0;
        if (report->mutants[i].header != NULL && !named) {
            return mutants_report_refuse(reader, "a header mutant is not one of the header constants");
        }
    }
    return found == listed->count || mutants_report_refuse(reader, "a mutant of the header constants is missing from the report");
}

static bool read_report(const struct report_reader *reader, const struct json_value *document)
{
    bool header = json_get_literal(document, "header_constants") != NULL;
    struct name_list keys = {report_keys, sizeof report_keys / sizeof report_keys[0] - (header ? 0 : HEADER_KEY_COUNT)};
    if (!mutants_report_exact(reader, document, keys, mutants_report_part_of("report")) || !read_label(reader, document) ||
        !read_tests(reader, document) || !read_header_constants(reader, document)) {
        return false;
    }
    const struct json_value *sources = json_get_literal(document, "sources");
    const struct json_value *mutants = json_get_literal(document, "mutants");
    if (sources->kind != JSON_ARRAY || mutants->kind != JSON_ARRAY) {
        return mutants_report_refuse(reader, "sources and mutants must be lists");
    }
    return mutants_report_sources(reader, sources) && mutants_report_mutants(reader, mutants) && check_header_mutants(reader);
}

bool mutants_report_compile(struct arena *arena, struct report_patterns *patterns)
{
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &patterns->label) &&
           regex_compile(arena, "[0-9a-f]{64}", &patterns->hash) && regex_compile(arena, "[0-9a-f]{16}", &patterns->ident) &&
           regex_compile(arena, "[a-z0-9_]+", &patterns->test_name);
}

static int compare_reports(const void *left, const void *right)
{
    return text_compare(((const struct mutant_report *)left)->label, ((const struct mutant_report *)right)->label);
}

static bool load_report(struct report_reader *reader, const struct report_place *place, struct text name, struct json_value *labels)
{
    struct report_file file;
    struct arena *arena = reader->context->arena;
    if (!mutants_report_open(reader->context, place, name, &file)) {
        return false;
    }
    reader->path = file.path;
    if (!read_report(reader, file.document)) {
        return false;
    }
    if (json_get(labels, reader->report->label) != NULL) {
        return judge_error_joined(reader->context, file.path, ": second report for ", reader->report->label);
    }
    json_put(arena, labels, reader->report->label, labels);
    return true;
}

bool mutants_load_reports(struct judge_context *context, const char *directory, struct mutant_reports *reports)
{
    struct report_place place = {directory, ": not a mutation report (only regular *.json files belong here)"};
    struct directory_listing listing;
    struct report_patterns patterns;
    struct report_reader reader = {context, directory, &patterns, NULL};
    struct json_value *labels = json_new(context->arena, JSON_OBJECT);
    if (!directory_exists(directory)) {
        return judge_error_joined(context, "results path is not a directory: ", directory, text_of(""));
    }
    if (!mutants_report_compile(context->arena, &patterns) || !directory_list(context->arena, directory, &listing, context->failure)) {
        return false;
    }
    reports->items = arena_allocate(context->arena, (listing.count + 1) * sizeof *reports->items);
    for (reports->count = 0; reports->count < listing.count; reports->count++) {
        reader.report = &reports->items[reports->count];
        if (!load_report(&reader, &place, listing.names[reports->count], labels)) {
            return false;
        }
    }
    qsort(reports->items, reports->count, sizeof *reports->items, compare_reports);
    return reports->count > 0 || judge_error_joined(context, "no mutation reports in ", directory, text_of(""));
}
