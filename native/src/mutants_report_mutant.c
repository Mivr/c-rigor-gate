#include "mutants_report.h"

#include <stdlib.h>
#include <string.h>

static const char *const mutant_keys[] = {"id",       "file",     "begin_offset", "end_offset", "original", "replacement",
                                          "operator", "function", "line",         "compile",    "runs",     "header"};
static const char *const mutant_header_keys[] = {"file", "name", "k", "baseline", "baseline_o0"};
static const char *const digest_keys[] = {"status", "hash"};
static const char *const compile_keys[] = {"status", "hash", "detail", "o0"};

static bool read_low(const struct report_reader *reader, const struct json_value *low, struct mutant *mutant)
{
    struct report_part part = {"mutant ", mutant->ident, " o0"};
    struct name_list keys = {digest_keys, sizeof digest_keys / sizeof digest_keys[0]};
    mutant->has_low = low != NULL;
    return low == NULL || (mutants_report_exact(reader, low, keys, part) && mutants_report_digest(reader, low, part, &mutant->low));
}

static bool read_compile(const struct report_reader *reader, const struct json_value *info, struct mutant *mutant)
{
    struct report_part part = {"mutant ", mutant->ident, ""};
    struct name_list keys = {compile_keys, sizeof compile_keys / sizeof compile_keys[0]};
    if (!pycheck_only_keys(info, keys) || json_get_literal(info, "status") == NULL || json_get_literal(info, "hash") == NULL) {
        return mutants_report_fail(reader, part, ": bad compile info");
    }
    return mutants_report_digest(reader, info, part, &mutant->object) && read_low(reader, json_get_literal(info, "o0"), mutant);
}

static bool knows_tests(const struct mutant_report *report, const struct json_value *runs)
{
    if (runs->kind != JSON_OBJECT) {
        return false;
    }
    for (size_t i = 0; i < runs->count; i++) {
        if (json_get(report->baseline_runs, runs->members[i].key) == NULL) {
            return false;
        }
    }
    return true;
}

static bool read_runs(const struct report_reader *reader, struct mutant *mutant)
{
    struct report_part part = {"mutant ", mutant->ident, ""};
    mutant->runs = json_get_literal(mutant->document, "runs");
    if (!knows_tests(reader->report, mutant->runs)) {
        return mutants_report_fail(reader, part, ": runs name unknown tests");
    }
    part.after = " run";
    for (size_t i = 0; i < mutant->runs->count; i++) {
        if (!mutants_report_run(reader, mutant->runs->members[i].value, part)) {
            return false;
        }
    }
    return true;
}

static bool read_fields(const struct report_reader *reader, struct mutant *mutant)
{
    const struct json_value *item = mutant->document;
    return mutants_report_text(reader, json_get_literal(item, "file"), mutants_report_part_of("file"), &mutant->file) &&
           mutants_report_integer(reader, json_get_literal(item, "line"), mutants_report_part_of("line")) && mutants_report_field(reader, item, "operator") &&
           mutants_report_text(reader, json_get_literal(item, "function"), mutants_report_part_of("function"), &mutant->function) &&
           mutants_report_field(reader, item, "original") && mutants_report_field(reader, item, "replacement");
}

static bool read_header(const struct report_reader *reader, struct mutant *mutant)
{
    struct report_part part = {"mutant ", mutant->ident, " header"};
    struct name_list keys = {mutant_header_keys, sizeof mutant_header_keys / sizeof mutant_header_keys[0]};
    mutant->header = json_get_literal(mutant->document, "header");
    if (mutant->header == NULL) {
        return true;
    }
    if (!mutants_report_exact(reader, mutant->header, keys, part) ||
        !mutants_report_text(reader, json_get_literal(mutant->header, "baseline"), part, &mutant->header_base) ||
        !mutants_report_text(reader, json_get_literal(mutant->header, "baseline_o0"), part, &mutant->header_base_low)) {
        return false;
    }
    bool lows = mutant->header_base_low.length > 0;
    bool fits = regex_fullmatch(&reader->patterns->hash, mutant->header_base) && (!lows || regex_fullmatch(&reader->patterns->hash, mutant->header_base_low));
    return (fits && lows == mutant->has_low) || mutants_report_fail(reader, part, ": bad baselines");
}

static bool read_mutant(const struct report_reader *reader, const struct json_value *item, struct mutant *mutant)
{
    struct name_list keys = {mutant_keys, sizeof mutant_keys / sizeof mutant_keys[0] - (json_get_literal(item, "header") == NULL ? 1 : 0)};
    memset(mutant, 0, sizeof *mutant);
    mutant->document = item;
    if (!mutants_report_exact(reader, item, keys, mutants_report_part_of("mutant")) ||
        !mutants_report_text(reader, json_get_literal(item, "id"), mutants_report_part_of("mutant id"), &mutant->ident)) {
        return false;
    }
    if (!regex_fullmatch(&reader->patterns->ident, mutant->ident)) {
        return mutants_report_refuse_value(reader, "bad mutant id ", json_get_literal(item, "id"));
    }
    return read_compile(reader, json_get_literal(item, "compile"), mutant) && read_runs(reader, mutant) && read_fields(reader, mutant) &&
           read_header(reader, mutant);
}

static int compare_mutants(const void *left, const void *right)
{
    const struct mutant *first = *(const struct mutant *const *)left;
    const struct mutant *second = *(const struct mutant *const *)right;
    int order = text_compare(first->ident, second->ident);
    return order != 0 ? order : text_compare(first->file, second->file);
}

static bool distinct_mutants(const struct report_reader *reader)
{
    const struct mutant_report *report = reader->report;
    const struct mutant **sorted = arena_allocate(reader->context->arena, (report->mutant_count + 1) * sizeof *sorted);
    for (size_t i = 0; i < report->mutant_count; i++) {
        sorted[i] = &report->mutants[i];
    }
    qsort(sorted, report->mutant_count, sizeof *sorted, compare_mutants);
    for (size_t i = 1; i < report->mutant_count; i++) {
        if (compare_mutants(&sorted[i - 1], &sorted[i]) == 0) {
            return mutants_report_refuse(reader, "duplicate mutant ids");
        }
    }
    return true;
}

static bool place_mutants(const struct report_reader *reader)
{
    struct arena *arena = reader->context->arena;
    struct mutant_report *report = reader->report;
    struct json_value *places = json_new(arena, JSON_OBJECT);
    report->places = places;
    for (size_t i = report->source_count; i > 0; i--) {
        if (json_get(places, report->sources[i - 1].file) == NULL) {
            json_put(arena, places, report->sources[i - 1].file, json_integer(arena, (long long)(i - 1)));
        }
    }
    for (size_t i = 0; i < report->mutant_count; i++) {
        const struct json_value *place = json_get(places, report->mutants[i].file);
        if (place == NULL) {
            return mutants_report_refuse(reader, "a mutant names a file that is not a source");
        }
        report->mutants[i].source = (size_t)place->integer;
    }
    return true;
}

bool mutants_report_mutants(const struct report_reader *reader, const struct json_value *entries)
{
    struct mutant_report *report = reader->report;
    report->mutants = arena_allocate(reader->context->arena, (entries->count + 1) * sizeof *report->mutants);
    report->mutant_count = entries->count;
    for (size_t i = 0; i < entries->count; i++) {
        if (!read_mutant(reader, entries->items[i], &report->mutants[i])) {
            return false;
        }
    }
    return distinct_mutants(reader) && place_mutants(reader);
}

struct text mutant_baseline(const struct mutant_report *report, const struct mutant *mutant)
{
    return mutant->header != NULL ? mutant->header_base : report->sources[mutant->source].baseline.hash;
}
