#include "mutants_report.h"

#include "buffer.h"
#include "pyrepr.h"

static const char *const run_keys[] = {"rc", "timed_out", "results", "limit"};

struct report_part mutants_report_part_of(const char *name)
{
    struct report_part part = {name, {"", 0}, ""};
    return part;
}

static void start_message(const struct report_reader *reader, struct report_part part, struct buffer *message)
{
    buffer_start(message, reader->context->arena);
    buffer_add_string(message, reader->path);
    buffer_add_string(message, ": ");
    buffer_add_string(message, part.before);
    buffer_add_text(message, part.ident);
    buffer_add_string(message, part.after);
}

bool mutants_report_fail(const struct report_reader *reader, struct report_part part, const char *why)
{
    struct buffer message;
    start_message(reader, part, &message);
    buffer_add_string(&message, why);
    return judge_internal_error(reader->context, buffer_text(&message));
}

bool mutants_report_bad(const struct report_reader *reader, struct report_part part, const char *why, const struct json_value *value)
{
    struct buffer message;
    start_message(reader, part, &message);
    buffer_add_string(&message, why);
    pyrepr_value(&message, value);
    return judge_internal_error(reader->context, buffer_text(&message));
}

bool mutants_report_exact(const struct report_reader *reader, const struct json_value *value, struct name_list keys, struct report_part part)
{
    if (pycheck_exact_keys(value, keys)) {
        return true;
    }
    struct buffer message;
    start_message(reader, part, &message);
    buffer_add_string(&message, " must be an object with exactly the keys ");
    pycheck_sorted_names(&message, keys);
    return judge_internal_error(reader->context, buffer_text(&message));
}

bool mutants_report_text(const struct report_reader *reader, const struct json_value *value, struct report_part part, struct text *text)
{
    if (value->kind != JSON_STRING) {
        return mutants_report_fail(reader, part, " must be a string");
    }
    *text = value->string;
    return true;
}

bool mutants_report_field(const struct report_reader *reader, const struct json_value *entry, const char *key)
{
    struct text ignored;
    return mutants_report_text(reader, json_get_literal(entry, key), mutants_report_part_of(key), &ignored);
}

bool mutants_report_refuse(const struct report_reader *reader, const char *why)
{
    return mutants_report_fail(reader, mutants_report_part_of(why), "");
}

bool mutants_report_refuse_value(const struct report_reader *reader, const char *why, const struct json_value *value)
{
    return mutants_report_bad(reader, mutants_report_part_of(why), "", value);
}

bool mutants_report_integer(const struct report_reader *reader, const struct json_value *value, struct report_part part)
{
    return value->kind == JSON_INTEGER || mutants_report_fail(reader, part, " must be an integer");
}

bool mutants_report_digest(const struct report_reader *reader, const struct json_value *info, struct report_part part, struct object_digest *digest)
{
    const struct json_value *status = json_get_literal(info, "status");
    digest->compiled = json_is_string(status, "ok");
    if (!digest->compiled && !json_is_string(status, "unviable")) {
        return mutants_report_bad(reader, part, ": bad compile status ", status);
    }
    if (!mutants_report_text(reader, json_get_literal(info, "hash"), part, &digest->hash)) {
        return false;
    }
    if (digest->compiled != regex_fullmatch(&reader->patterns->hash, digest->hash)) {
        return mutants_report_fail(reader, part, ": hash does not match status");
    }
    return true;
}

static bool run_values(const struct report_reader *reader, const struct json_value *run, struct report_part part)
{
    struct text ignored;
    const struct json_value *timed_out = json_get_literal(run, "timed_out");
    const struct json_value *results = json_get_literal(run, "results");
    if (timed_out->kind != JSON_TRUE && timed_out->kind != JSON_FALSE) {
        return mutants_report_fail(reader, part, ": timed_out must be a boolean");
    }
    if (results->kind != JSON_NULL && !mutants_report_text(reader, results, part, &ignored)) {
        return false;
    }
    return mutants_report_integer(reader, json_get_literal(run, "rc"), part);
}

static bool known_limit(const struct report_reader *reader, const struct json_value *limit, struct report_part part)
{
    bool known = limit == NULL || json_is_string(limit, "adaptive") || json_is_string(limit, "longest");
    return known || mutants_report_fail(reader, part, ": limit must be adaptive or longest");
}

bool mutants_report_run(const struct report_reader *reader, const struct json_value *run, struct report_part part)
{
    struct text ignored;
    const struct json_value *limit = run->kind == JSON_OBJECT ? json_get_literal(run, "limit") : NULL;
    struct name_list keys = {run_keys, sizeof run_keys / sizeof run_keys[0] - (limit == NULL ? 1 : 0)};
    if (run->kind == JSON_OBJECT && run->count == 1 && json_get_literal(run, "killed_by") != NULL) {
        return mutants_report_text(reader, json_get_literal(run, "killed_by"), part, &ignored);
    }
    return mutants_report_exact(reader, run, keys, part) && run_values(reader, run, part) && known_limit(reader, limit, part);
}
