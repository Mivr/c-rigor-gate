#include "mutants_perf.h"

#include "directory.h"

static const char *const evidence_keys[] = {"schema", "label", "targets"};
static const char *const target_keys[] = {"baseline", "mutants"};

static bool check_records(const struct report_reader *reader, const struct json_value *value, const char *what)
{
    bool valid = value->kind == JSON_ARRAY;
    for (size_t i = 0; valid && i < value->count; i++) {
        valid = value->items[i]->kind == JSON_OBJECT;
    }
    return valid || mutants_report_fail(reader, mutants_report_part_of(what), " must be a list of objects");
}

static bool check_target(const struct report_reader *reader, const struct json_member *target)
{
    struct name_list keys = {target_keys, sizeof target_keys / sizeof target_keys[0]};
    const struct json_value *mutants = json_get_literal(target->value, "mutants");
    if (!regex_fullmatch(&reader->patterns->label, target->key) || !pycheck_exact_keys(target->value, keys) || mutants->kind != JSON_OBJECT) {
        return mutants_report_refuse_value(reader, "bad target ", json_string(reader->context->arena, target->key));
    }
    if (!check_records(reader, json_get_literal(target->value, "baseline"), "baseline")) {
        return false;
    }
    for (size_t i = 0; i < mutants->count; i++) {
        if (!check_records(reader, mutants->members[i].value, "mutant records")) {
            return false;
        }
    }
    return true;
}

static bool check_evidence(const struct report_reader *reader, const struct json_value *document)
{
    struct name_list keys = {evidence_keys, sizeof evidence_keys / sizeof evidence_keys[0]};
    const struct json_value *schema = json_get_literal(document, "schema");
    if (!pycheck_exact_keys(document, keys) || schema->kind != JSON_INTEGER || !json_number_equals(schema, 1)) {
        return mutants_report_refuse(reader, "not a perf evidence file (schema 1)");
    }
    const struct json_value *label = json_get_literal(document, "label");
    const struct json_value *targets = json_get_literal(document, "targets");
    if (label->kind != JSON_STRING || !regex_fullmatch(&reader->patterns->label, label->string) || targets->kind != JSON_OBJECT) {
        return mutants_report_refuse(reader, "bad label or targets");
    }
    for (size_t i = 0; i < targets->count; i++) {
        if (!check_target(reader, &targets->members[i])) {
            return false;
        }
    }
    return true;
}

static bool load_file(struct report_reader *reader, const struct report_place *place, struct text name, struct json_value *evidence)
{
    struct report_file file;
    if (!mutants_report_open(reader->context, place, name, &file)) {
        return false;
    }
    reader->path = file.path;
    if (!check_evidence(reader, file.document)) {
        return false;
    }
    struct text label = json_get_literal(file.document, "label")->string;
    if (json_get(evidence, label) != NULL) {
        struct report_part part = {"second perf evidence for ", label, ""};
        return mutants_report_fail(reader, part, "");
    }
    json_put(reader->context->arena, evidence, label, json_get_literal(file.document, "targets"));
    return true;
}

bool mutants_load_evidence(struct judge_context *context, const char *directory, struct json_value **evidence)
{
    struct report_place place = {directory, ": not a perf evidence file (only regular *.json files belong here)"};
    struct directory_listing listing;
    struct report_patterns patterns;
    struct report_reader reader = {context, directory, &patterns, NULL};
    *evidence = json_new(context->arena, JSON_OBJECT);
    if (directory == NULL || !directory_exists(directory)) {
        return true;
    }
    if (!mutants_report_compile(context->arena, &patterns) || !directory_list(context->arena, directory, &listing, context->failure)) {
        return false;
    }
    for (size_t i = 0; i < listing.count; i++) {
        if (!load_file(&reader, &place, listing.names[i], *evidence)) {
            return false;
        }
    }
    return true;
}
