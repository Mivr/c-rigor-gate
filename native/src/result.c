#include "result.h"

#include "buffer.h"
#include "json_write.h"
#include "pyaccess.h"

#include <stdlib.h>

struct sortable_finding {
    struct text bytes;
    struct json_value *finding;
};

void result_start(struct arena *arena, struct gate_result *result, struct text gate)
{
    result->gate = gate;
    result->findings = json_new(arena, JSON_ARRAY);
    result->metadata = json_new(arena, JSON_OBJECT);
}

struct json_value *result_add_finding(struct arena *arena, struct gate_result *result, const char *rule,
                                      enum severity severity)
{
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "rule", json_literal(arena, rule));
    json_put_literal(arena, finding, "severity", json_literal(arena, severity == SEVERITY_ERROR ? "error" : "info"));
    json_append(arena, result->findings, finding);
    return finding;
}

bool result_passes(const struct gate_result *result)
{
    for (size_t i = 0; i < result->findings->count; i++) {
        if (json_is_string(json_get_literal(result->findings->items[i], "severity"), "error")) {
            return false;
        }
    }
    return true;
}

static int compare_findings(const void *left, const void *right)
{
    const struct sortable_finding *first = left;
    const struct sortable_finding *second = right;
    return text_compare(first->bytes, second->bytes);
}

bool result_sort_findings(struct arena *arena, const struct json_value *findings, struct json_value **sorted, struct failure *failure)
{
    size_t count = findings->count;
    struct sortable_finding *entries = arena_allocate(arena, (count + 1) * sizeof *entries);
    for (size_t i = 0; i < count; i++) {
        entries[i].finding = findings->items[i];
        if (!json_canonical_sort_key(arena, entries[i].finding, &entries[i].bytes, failure)) {
            return false;
        }
    }
    qsort(entries, count, sizeof *entries, compare_findings);
    *sorted = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < count; i++) {
        json_append(arena, *sorted, entries[i].finding);
    }
    return true;
}

static bool check_severities(struct arena *arena, const struct gate_result *result, struct failure *failure)
{
    struct pyaccess access = {arena, failure};
    for (size_t i = 0; i < result->findings->count; i++) {
        struct json_value *severity = NULL;
        if (!pyaccess_key(access, result->findings->items[i], "severity", &severity)) {
            return false;
        }
        if (json_is_string(severity, "error")) {
            return true;
        }
    }
    return true;
}

bool result_bytes(struct arena *arena, const struct gate_result *result, struct text *bytes, struct failure *failure)
{
    struct json_value *findings = NULL;
    if (!check_severities(arena, result, failure) || !result_sort_findings(arena, result->findings, &findings, failure)) {
        return false;
    }
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "gate", json_string(arena, result->gate));
    json_put_literal(arena, document, "status", json_literal(arena, result_passes(result) ? "PASS" : "FAIL"));
    json_put_literal(arena, document, "findings", findings);
    json_put_literal(arena, document, "metadata", result->metadata);
    return json_canonical_bytes(arena, document, bytes, failure);
}

void result_internal_error(struct arena *arena, struct gate_result *result, const struct failure *failure)
{
    struct buffer error;
    buffer_start(&error, arena);
    buffer_add_string(&error, failure->kind);
    buffer_add_string(&error, ": ");
    buffer_add_text(&error, failure->message);
    result->findings = json_new(arena, JSON_ARRAY);
    result->metadata = json_new(arena, JSON_OBJECT);
    result_add_finding(arena, result, "internal-error", SEVERITY_ERROR);
    json_put_literal(arena, result->metadata, "error", json_string(arena, buffer_text(&error)));
}
