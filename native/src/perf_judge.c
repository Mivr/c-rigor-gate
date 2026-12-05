#include "perf_judge.h"

#include "buffer.h"
#include "json_read.h"
#include "json_read_number.h"
#include "json_write.h"
#include "pycheck.h"
#include "pyint.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *const counters[] = {"instructions", "libc_bytes"};
static const char *const statuses[] = {"ok", "gen-overflow", "run-error", "crash", "timeout"};

enum { COUNTER_COUNT = 2, STATUS_COUNT = 5, SLACK = 16, LOG_ADDITIVE_FLOOR = 64, RATIO_SPACE = 400 };

struct record_line {
    struct text path;
    size_t number;
    struct text raw;
};

static bool line_problem(struct pyaccess access, const struct record_line *line, const char *why, struct text detail)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_text(&message, line->path);
    buffer_add_byte(&message, ':');
    buffer_add_unsigned(&message, line->number);
    buffer_add_string(&message, why);
    buffer_add_text(&message, detail);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool parse_line(struct pyaccess access, const struct record_line *line, struct buffer *found)
{
    struct json_value *record = NULL;
    struct failure inner;
    failure_clear(&inner);
    if (!json_parse(access.arena, line->raw, &record, &inner)) {
        if (!failure_is_value_error(&inner)) {
            return pyaccess_raise(access, inner.kind, inner.message);
        }
        return line_problem(access, line, ": not JSON: ", inner.message);
    }
    if (record->kind != JSON_OBJECT) {
        return line_problem(access, line, ": a record must be an object", text_of(""));
    }
    buffer_add(found, (const char *)&record, sizeof record);
    return true;
}

bool perf_parse_records(struct pyaccess access, struct text path, struct text data, struct perf_records *records)
{
    struct buffer found;
    buffer_start(&found, access.arena);
    struct record_line line = {path, 0, {"", 0}};
    size_t start = 0;
    while (start <= data.length) {
        const char *newline = memchr(data.bytes + start, '\n', data.length - start);
        size_t end = newline == NULL ? data.length : (size_t)(newline - data.bytes);
        line.number++;
        line.raw.bytes = data.bytes + start;
        line.raw.length = end - start;
        if (line.raw.length > 0 && !parse_line(access, &line, &found)) {
            return false;
        }
        start = end + 1;
    }
    *records = perf_records_of((struct json_value **)(void *)found.bytes, found.length / sizeof(struct json_value *));
    return true;
}

struct perf_records perf_records_of(struct json_value **items, size_t count)
{
    bool probed = count > 0 && json_get_literal(items[0], "probe") != NULL;
    struct perf_records records = {probed ? items + 1 : items, probed ? count - 1 : count, probed ? items[0] : NULL};
    return records;
}

bool perf_worker_counts(struct pyaccess access, const struct perf_records *records)
{
    const struct json_value *probe = records->probe;
    struct buffer message;
    if (probe == NULL || json_is_string(json_get_literal(probe, "probe"), "perf_event_open")) {
        return true;
    }
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "the worker cannot count instructions: the gate's probe, which runs no product code, says ");
    if (!json_write_canonical(&message, probe, access.failure)) {
        return false;
    }
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool natural_in_64_bits(const struct json_value *value)
{
    return value != NULL && json_is_natural(value) && value->digits.length == 0;
}

static bool positive_integer(const struct json_value *value)
{
    return natural_in_64_bits(value) && value->integer > 0;
}

static bool sized_ok(const struct json_value *record)
{
    const struct json_value *status = json_get_literal(record, "status");
    return status != NULL && json_is_string(status, "ok") && positive_integer(json_get_literal(record, "n"));
}

static bool counted(const struct json_value *record)
{
    for (size_t i = 0; i < COUNTER_COUNT; i++) {
        const struct json_value *count = json_get_literal(record, counters[i]);
        if (!natural_in_64_bits(count)) {
            return false;
        }
    }
    return true;
}

static bool measured(const struct json_value *record)
{
    const struct json_value *counter = json_get_literal(record, "counter");
    return counter != NULL && json_is_string(counter, "perf_event_open");
}

enum perf_usable perf_usable(const struct perf_records *records)
{
    if (records->count < 2) {
        return PERF_RECORD_BAD;
    }
    const struct json_value *first = records->items[0];
    const struct json_value *last = records->items[records->count - 1];
    if (!sized_ok(first) || !sized_ok(last) ||
        json_integer_compare(json_get_literal(first, "n"), json_get_literal(last, "n")) >= 0) {
        return PERF_RECORD_BAD;
    }
    if (!measured(first) || !measured(last)) {
        return PERF_UNAVAILABLE;
    }
    return counted(first) && counted(last) ? PERF_USABLE : PERF_RECORD_BAD;
}

static bool log_ratio(struct pyaccess access, const struct perf_measure *measure, double growth, double *ratio)
{
    if (strcmp(measure->cost_class, "O(log n)") == 0) {
        *ratio = 1 + log2(growth) / 4;
        return true;
    }
    struct text smallest = pyint_compare(measure->first_size, text_of("2")) < 0 ? text_of("2") : measure->first_size;
    double top = pyint_log2(access.arena, measure->last_size);
    *ratio = 1.10 * growth * top / pyint_log2(access.arena, smallest);
    return true;
}

static bool ratio_limit(struct pyaccess access, const struct perf_measure *measure, double *ratio)
{
    double growth = 0.0;
    if (!pyint_true_divide(access, measure->last_size, measure->first_size, &growth)) {
        return false;
    }
    if (strcmp(measure->cost_class, "O(1)") == 0) {
        *ratio = 1.10;
        return true;
    }
    if (strcmp(measure->cost_class, "O(n)") == 0) {
        *ratio = 1.10 * growth;
        return true;
    }
    return log_ratio(access, measure, growth, ratio);
}

static struct text plus(struct arena *arena, struct text digits, unsigned long long number)
{
    struct buffer small;
    buffer_start(&small, arena);
    buffer_add_unsigned(&small, number);
    return pyint_add(arena, digits, buffer_text(&small));
}

bool perf_limit(struct pyaccess access, const struct perf_measure *measure, struct text first_count, struct text *bound)
{
    double ratio = 0.0;
    double count = 0.0;
    struct text floored;
    if (!ratio_limit(access, measure, &ratio) || !pyint_to_double(access, first_count, &count) ||
        !pyint_floor(access, ratio * count, &floored)) {
        return false;
    }
    *bound = plus(access.arena, floored, SLACK);
    if (strcmp(measure->cost_class, "O(log n)") == 0) {
        struct text tenth = pyint_tenth(first_count);
        struct text step = pyint_compare(tenth, text_of("64")) < 0 ? text_of("64") : tenth;
        struct text additive = plus(access.arena, pyint_add(access.arena, first_count, step), SLACK);
        *bound = pyint_compare(*bound, additive) < 0 ? additive : *bound;
    }
    return true;
}

static bool ratio_text(struct pyaccess access, struct text first, struct text last, struct json_value **ratio)
{
    double quotient = 0.0;
    if (text_is(first, "0")) {
        *ratio = json_literal(access.arena, "inf");
        return true;
    }
    if (!pyint_true_divide(access, last, first, &quotient)) {
        return false;
    }
    struct buffer out;
    buffer_start(&out, access.arena);
    int written = snprintf(buffer_reserve(&out, RATIO_SPACE), RATIO_SPACE, "%.3f", quotient);
    buffer_commit(&out, (size_t)written);
    *ratio = json_string(access.arena, buffer_text(&out));
    return true;
}

struct counter_pair {
    const char *field;
    const struct json_value *first;
    const struct json_value *last;
};

static void put_item(struct arena *arena, struct json_value *item, const char *key, const struct json_value *value)
{
    json_put_literal(arena, item, key, (struct json_value *)(size_t)value);
}

static struct json_value *counter_item(struct arena *arena, const struct counter_pair *pair)
{
    struct json_value *item = json_new(arena, JSON_OBJECT);
    put_item(arena, item, "counter", json_literal(arena, pair->field));
    put_item(arena, item, "n1", json_get_literal(pair->first, "n"));
    put_item(arena, item, "n2", json_get_literal(pair->last, "n"));
    put_item(arena, item, "count1", json_get_literal(pair->first, pair->field));
    put_item(arena, item, "count2", json_get_literal(pair->last, pair->field));
    return item;
}

static bool exceeded_counter(struct pyaccess access, const struct perf_measure *measure, const struct counter_pair *pair,
                             struct json_value *found)
{
    const struct json_value *first_count = json_get_literal(pair->first, pair->field);
    const struct json_value *last_count = json_get_literal(pair->last, pair->field);
    struct text first = pyint_digits(access.arena, first_count);
    struct text last = pyint_digits(access.arena, last_count);
    struct text bound;
    struct json_value *ratio = NULL;
    if (!perf_limit(access, measure, first, &bound) || pyint_compare(last, bound) <= 0) {
        return !access.failure->raised;
    }
    if (!ratio_text(access, first, last, &ratio)) {
        return false;
    }
    struct json_value *item = counter_item(access.arena, pair);
    put_item(access.arena, item, "ratio", ratio);
    put_item(access.arena, item, "limit", json_integer_from_digits(access.arena, bound));
    json_append(access.arena, found, item);
    return true;
}

bool perf_exceeded(struct pyaccess access, struct text cost_class, const struct perf_records *records, struct json_value **found)
{
    *found = json_new(access.arena, JSON_ARRAY);
    struct counter_pair pair = {"", records->items[0], records->items[records->count - 1]};
    struct perf_measure measure = {arena_copy(access.arena, cost_class.bytes, cost_class.length), {"", 0}, {"", 0}};
    measure.first_size = pyint_digits(access.arena, json_get_literal(pair.first, "n"));
    measure.last_size = pyint_digits(access.arena, json_get_literal(pair.last, "n"));
    for (size_t i = 0; i < COUNTER_COUNT; i++) {
        pair.field = counters[i];
        if (!exceeded_counter(access, &measure, &pair, *found)) {
            return false;
        }
    }
    return true;
}

struct json_value *perf_status_of(struct arena *arena, const struct perf_records *records)
{
    struct name_list known = {statuses, STATUS_COUNT};
    for (size_t i = 0; i < records->count; i++) {
        struct json_value *status = json_get_literal(records->items[i], "status");
        if (status == NULL || !json_is_string(status, "ok")) {
            bool named = status != NULL && status->kind == JSON_STRING && pycheck_name_in(status->string, known);
            return named ? status : json_literal(arena, "malformed");
        }
    }
    return json_literal(arena, "malformed");
}
