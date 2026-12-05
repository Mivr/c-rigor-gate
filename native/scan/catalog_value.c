#include "catalog.h"

enum { DEPTH_LIMIT = 64 };

struct reading {
    struct catalog_scan *scan;
    size_t unit;
    const struct catalog_source *source;
    size_t end;
    size_t depth;
};

static bool sum(struct reading *reading, size_t *index, struct catalog_number *number);

static bool token_at(const struct reading *reading, size_t index, const char *spelling)
{
    return index < reading->end && catalog_token_is(reading->source, index, spelling);
}

static bool group(struct reading *reading, size_t *index, struct catalog_number *number)
{
    size_t close = catalog_matching(reading->source, *index);
    size_t inner = *index + 1;
    if (close >= reading->end || reading->depth >= DEPTH_LIMIT) {
        return false;
    }
    size_t outer = reading->end;
    reading->end = close;
    reading->depth++;
    bool read = sum(reading, &inner, number) && inner == close;
    reading->depth--;
    reading->end = outer;
    *index = close + 1;
    return read;
}

static bool literal(struct reading *reading, size_t *index, struct catalog_number *number)
{
    struct text spelling = reading->source->tokens[*index].text;
    *index += 1;
    return catalog_number_read(spelling, number);
}

static bool constant(struct reading *reading, size_t *index, struct catalog_number *number)
{
    struct text name = reading->source->tokens[*index].text;
    *index += 1;
    return catalog_constant_value(reading->scan, reading->unit, name, number);
}

static bool primary(struct reading *reading, size_t *index, struct catalog_number *number)
{
    struct catalog_place place = {reading->scan, reading->unit, {*index, reading->end}};
    if (*index >= reading->end) {
        return false;
    }
    if (token_at(reading, *index, "(")) {
        return group(reading, index, number);
    }
    if (token_at(reading, *index, "sizeof")) {
        return catalog_sizeof_type(place, index, number);
    }
    if (token_at(reading, *index, "__builtin_offsetof")) {
        return catalog_offsetof(place, index, number);
    }
    if (catalog_token_kind_is(reading->source, *index, CATALOG_NUMBER)) {
        return literal(reading, index, number);
    }
    return catalog_token_kind_is(reading->source, *index, CATALOG_NAME) && constant(reading, index, number);
}

static bool unary(struct reading *reading, size_t *index, struct catalog_number *number)
{
    if (!token_at(reading, *index, "-")) {
        return primary(reading, index, number);
    }
    *index += 1;
    if (reading->depth >= DEPTH_LIMIT) {
        return false;
    }
    reading->depth++;
    bool read = unary(reading, index, number);
    reading->depth--;
    number->negative = !number->negative && number->magnitude > 0;
    return read;
}

static bool product(struct reading *reading, size_t *index, struct catalog_number *number)
{
    bool read = unary(reading, index, number);
    while (read && token_at(reading, *index, "*")) {
        struct catalog_number right;
        *index += 1;
        read = unary(reading, index, &right) && catalog_number_multiply(number, *number, right);
    }
    return read;
}

static bool sum(struct reading *reading, size_t *index, struct catalog_number *number)
{
    bool read = product(reading, index, number);
    while (read && (token_at(reading, *index, "+") || token_at(reading, *index, "-"))) {
        bool minus = token_at(reading, *index, "-");
        struct catalog_number right;
        *index += 1;
        read = product(reading, index, &right);
        right.negative = minus ? !right.negative && right.magnitude > 0 : right.negative;
        read = read && catalog_number_add(number, *number, right);
    }
    return read;
}

bool catalog_evaluate(struct catalog_place place, struct catalog_number *number)
{
    struct reading reading = {place.scan, place.unit, &place.scan->units[place.unit].source, place.span.end, 0};
    size_t index = place.span.start;
    *number = (struct catalog_number){false, 0};
    return place.span.end > place.span.start && sum(&reading, &index, number) && index == place.span.end;
}

struct text catalog_span_text(struct arena *arena, const struct catalog_source *source, struct catalog_span span)
{
    struct buffer spelled;
    buffer_start(&spelled, arena);
    for (size_t i = span.start; i < span.end && i < source->count; i++) {
        bool joined = i == span.start || catalog_token_is(source, i, ".") || catalog_token_is(source, i - 1, ".");
        buffer_add_string(&spelled, joined ? "" : " ");
        buffer_add_text(&spelled, source->tokens[i].text);
    }
    return buffer_text(&spelled);
}
