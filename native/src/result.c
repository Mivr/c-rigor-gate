#include "result.h"

#include "buffer.h"
#include "json_write.h"
#include "pyaccess.h"

#include <stdlib.h>

enum { KEY_CHUNK = 1 << 19, RESULT_FRAME = 4096 };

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

static struct json_value *previous_value(const struct gate_result *result, const char *key)
{
    size_t count = result->findings->count;
    return count > 1 ? json_get_literal(result->findings->items[count - 2], key) : NULL;
}

struct json_value *result_shared_text(struct arena *arena, const struct gate_result *result, const char *key, struct text value)
{
    struct json_value *previous = previous_value(result, key);
    bool same = previous != NULL && previous->kind == JSON_STRING && text_equal(previous->string, value);
    return same ? previous : json_string(arena, value);
}

struct json_value *result_shared_integer(struct arena *arena, const struct gate_result *result, const char *key, long long value)
{
    struct json_value *previous = previous_value(result, key);
    bool same = previous != NULL && previous->kind == JSON_INTEGER && previous->digits.length == 0 && previous->integer == value;
    return same ? previous : json_integer(arena, value);
}

struct json_value *result_add_finding(struct arena *arena, struct gate_result *result, const char *rule,
                                      enum severity severity)
{
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    const char *level = severity == SEVERITY_ERROR ? "error" : "info";
    json_append(arena, result->findings, finding);
    json_put_literal(arena, finding, "rule", result_shared_text(arena, result, "rule", text_of(rule)));
    json_put_literal(arena, finding, "severity", result_shared_text(arena, result, "severity", text_of(level)));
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

static void place_keys(const struct buffer *keys, struct sortable_finding *entries, size_t first, size_t end)
{
    size_t offset = 0;
    for (size_t i = first; i < end; i++) {
        entries[i].bytes.bytes = keys->bytes + offset;
        offset += entries[i].bytes.length;
    }
}

static bool sort_keys(struct arena *arena, const struct json_value *findings, struct sortable_finding *entries, struct failure *failure)
{
    struct buffer keys;
    buffer_start(&keys, arena);
    size_t first = 0;
    for (size_t i = 0; i < findings->count; i++) {
        size_t start = keys.length;
        entries[i].finding = findings->items[i];
        if (!json_add_sort_key(&keys, entries[i].finding, failure)) {
            return false;
        }
        entries[i].bytes.length = keys.length - start;
        if (keys.length >= KEY_CHUNK || i + 1 == findings->count) {
            place_keys(&keys, entries, first, i + 1);
            buffer_start(&keys, arena);
            first = i + 1;
        }
    }
    return true;
}

static bool sorted_entries(struct arena *arena, const struct json_value *findings, struct sortable_finding **entries, struct failure *failure)
{
    *entries = arena_allocate(arena, (findings->count + 1) * sizeof **entries);
    if (!sort_keys(arena, findings, *entries, failure)) {
        return false;
    }
    qsort(*entries, findings->count, sizeof **entries, compare_findings);
    return true;
}

static size_t keys_length(const struct sortable_finding *entries, size_t count)
{
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        total += entries[i].bytes.length;
    }
    return total;
}

struct sorted_findings {
    struct json_value *array;
    size_t key_bytes;
};

static bool sort_in_scratch(struct arena *arena, const struct json_value *findings, struct sorted_findings *sorted, struct failure *failure)
{
    struct arena scratch;
    arena_open(&scratch);
    struct sortable_finding *entries = NULL;
    bool ordered = sorted_entries(&scratch, findings, &entries, failure);
    if (ordered) {
        sorted->key_bytes = keys_length(entries, findings->count);
        sorted->array = json_sized(arena, JSON_ARRAY, findings->count);
        for (size_t i = 0; i < findings->count; i++) {
            json_append(arena, sorted->array, entries[i].finding);
        }
    } else if (failure->raised) {
        failure->message.bytes = arena_copy(arena, failure->message.bytes, failure->message.length);
    }
    arena_close(&scratch);
    return ordered;
}

bool result_sort_findings(struct arena *arena, const struct json_value *findings, struct json_value **sorted, struct failure *failure)
{
    struct sorted_findings made = {NULL, 0};
    bool ordered = sort_in_scratch(arena, findings, &made, failure);
    *sorted = made.array;
    return ordered;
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
    struct sorted_findings findings = {NULL, 0};
    if (!check_severities(arena, result, failure) || !sort_in_scratch(arena, result->findings, &findings, failure)) {
        return false;
    }
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "gate", json_string(arena, result->gate));
    json_put_literal(arena, document, "status", json_literal(arena, result_passes(result) ? "PASS" : "FAIL"));
    json_put_literal(arena, document, "findings", findings.array);
    json_put_literal(arena, document, "metadata", result->metadata);
    struct buffer out;
    buffer_start(&out, arena);
    buffer_reserve(&out, findings.key_bytes + RESULT_FRAME);
    bool written = json_add_canonical(&out, document, failure);
    *bytes = buffer_text(&out);
    return written;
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
