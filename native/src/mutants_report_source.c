#include "mutants_report.h"

#include <string.h>

static const char *const source_keys[] = {"file",   "sha256",   "definitions", "functions", "skipped",
                                          "hidden", "baseline", "baseline_o0", "original"};
static const char *const digest_keys[] = {"status", "hash"};
static const char *const function_keys[] = {"name", "line", "reason"};
static const char *const skipped_keys[] = {"name", "file", "reason"};
static const char *const hidden_keys[] = {"function", "macro", "line", "defined_in"};
static const char *const built_keys[] = {"baseline", "baseline_o0", "original"};

static bool is_function(const struct json_value *item)
{
    struct name_list keys = {function_keys, sizeof function_keys / sizeof function_keys[0]};
    return pycheck_only_keys(item, keys) && json_get_literal(item, "name") != NULL && json_get_literal(item, "line") != NULL;
}

static bool read_function(const struct report_reader *reader, const struct json_value *item, struct mutant_source *source)
{
    struct text name;
    if (!is_function(item)) {
        return mutants_report_refuse(reader, "a function entry must be {name, line} or {name, line, reason}");
    }
    if (!mutants_report_text(reader, json_get_literal(item, "name"), mutants_report_part_of("function name"), &name) ||
        !mutants_report_integer(reader, json_get_literal(item, "line"), mutants_report_part_of("function line"))) {
        return false;
    }
    const struct json_value *reason = json_get_literal(item, "reason");
    if (reason != NULL && !json_is_string(reason, "no-mutable-token")) {
        return mutants_report_refuse_value(reader, "bad function reason ", reason);
    }
    if (reason != NULL) {
        source->unmutated[source->unmutated_count++] = name;
    }
    source->functions[source->function_count++] = name;
    return true;
}

static bool read_functions(const struct report_reader *reader, const struct json_value *entries, struct mutant_source *source)
{
    source->functions = arena_allocate(reader->context->arena, (entries->count + 1) * sizeof *source->functions);
    source->unmutated = arena_allocate(reader->context->arena, (entries->count + 1) * sizeof *source->unmutated);
    for (size_t i = 0; i < entries->count; i++) {
        if (!read_function(reader, entries->items[i], source)) {
            return false;
        }
    }
    return true;
}

static bool check_skipped(const struct report_reader *reader, const struct json_value *entries)
{
    struct name_list keys = {skipped_keys, sizeof skipped_keys / sizeof skipped_keys[0]};
    if (entries->kind != JSON_ARRAY) {
        return mutants_report_refuse(reader, "skipped must be a list");
    }
    for (size_t i = 0; i < entries->count; i++) {
        const struct json_value *entry = entries->items[i];
        if (!mutants_report_exact(reader, entry, keys, mutants_report_part_of("skipped function"))) {
            return false;
        }
        const struct json_value *reason = json_get_literal(entry, "reason");
        if (!json_is_string(reason, "macro") && !json_is_string(reason, "header")) {
            return mutants_report_refuse_value(reader, "bad reason ", reason);
        }
        if (!mutants_report_field(reader, entry, "name") ||
            !mutants_report_field(reader, entry, "file")) {
            return false;
        }
    }
    return true;
}

static bool check_hidden(const struct report_reader *reader, const struct json_value *entries)
{
    struct name_list keys = {hidden_keys, sizeof hidden_keys / sizeof hidden_keys[0]};
    if (entries->kind != JSON_ARRAY) {
        return mutants_report_refuse(reader, "hidden must be a list");
    }
    for (size_t i = 0; i < entries->count; i++) {
        const struct json_value *entry = entries->items[i];
        if (!mutants_report_exact(reader, entry, keys, mutants_report_part_of("hidden code entry")) ||
            !mutants_report_field(reader, entry, "function") ||
            !mutants_report_field(reader, entry, "macro") ||
            !mutants_report_integer(reader, json_get_literal(entry, "line"), mutants_report_part_of("line")) ||
            !mutants_report_field(reader, entry, "defined_in")) {
            return false;
        }
    }
    return true;
}

static bool check_shape(const struct report_reader *reader, const struct json_value *entry)
{
    struct name_list keys = {source_keys, sizeof source_keys / sizeof source_keys[0]};
    struct name_list digests = {digest_keys, sizeof digest_keys / sizeof digest_keys[0]};
    if (!mutants_report_exact(reader, entry, keys, mutants_report_part_of("source"))) {
        return false;
    }
    for (size_t i = 0; i < sizeof built_keys / sizeof built_keys[0]; i++) {
        if (!mutants_report_exact(reader, json_get_literal(entry, built_keys[i]), digests, mutants_report_part_of(built_keys[i]))) {
            return false;
        }
    }
    if (json_get_literal(entry, "functions")->kind != JSON_ARRAY) {
        return mutants_report_refuse(reader, "functions must be a list");
    }
    return true;
}

static bool read_digests(const struct report_reader *reader, const struct json_value *entry, struct mutant_source *source)
{
    return mutants_report_digest(reader, json_get_literal(entry, "baseline"), mutants_report_part_of("baseline"), &source->baseline) &&
           mutants_report_digest(reader, json_get_literal(entry, "original"), mutants_report_part_of("original"), &source->original) &&
           mutants_report_digest(reader, json_get_literal(entry, "baseline_o0"), mutants_report_part_of("baseline_o0"), &source->low);
}

static bool read_source(const struct report_reader *reader, const struct json_value *entry, struct mutant_source *source)
{
    memset(source, 0, sizeof *source);
    if (!check_shape(reader, entry) || !read_functions(reader, json_get_literal(entry, "functions"), source) ||
        !read_digests(reader, entry, source)) {
        return false;
    }
    source->definitions = json_get_literal(entry, "definitions");
    source->skipped = json_get_literal(entry, "skipped");
    source->hidden = json_get_literal(entry, "hidden");
    return mutants_report_text(reader, json_get_literal(entry, "file"), mutants_report_part_of("file"), &source->file) &&
           mutants_report_integer(reader, source->definitions, mutants_report_part_of("definitions")) && check_skipped(reader, source->skipped) &&
           check_hidden(reader, source->hidden);
}

bool mutants_report_sources(const struct report_reader *reader, const struct json_value *entries)
{
    struct mutant_report *report = reader->report;
    report->sources = arena_allocate(reader->context->arena, (entries->count + 1) * sizeof *report->sources);
    report->source_count = entries->count;
    for (size_t i = 0; i < entries->count; i++) {
        if (!read_source(reader, entries->items[i], &report->sources[i])) {
            return false;
        }
    }
    return true;
}
