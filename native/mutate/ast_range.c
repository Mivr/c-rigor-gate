#include "ast_range.h"

#include "code_text.h"

static const long long largest_offset = 1LL << 40;

struct point {
    bool plain;
    bool has_origin;
    struct ast_place place;
    struct ast_origin origin;
};

static size_t read_number(struct work work, const struct json_value *value)
{
    if (value->kind != JSON_INTEGER || value->digits.length > 0 || value->integer < 0 || value->integer > largest_offset) {
        ast_malformed(work);
        return 0;
    }
    return (size_t)value->integer;
}

static struct ast_place read_place(struct ast_reader *reader, const struct json_value *location)
{
    if (ast_member(location, "file") != NULL) {
        reader->file = ast_text(reader->work, location, "file");
    }
    reader->main_seen = reader->main_seen || text_equal(reader->file, reader->main);
    const struct json_value *offset = ast_member(location, "offset");
    const struct json_value *length = ast_member(location, "tokLen");
    struct ast_place place = {.file = reader->file, .has_offset = offset != NULL};
    place.offset = offset == NULL ? 0 : read_number(reader->work, offset);
    place.length = length == NULL ? 0 : read_number(reader->work, length);
    return place;
}

static const struct json_value *required(struct ast_reader *reader, const struct json_value *object, const char *key)
{
    const struct json_value *value = ast_object(reader->work, object, key);
    if (value == NULL) {
        ast_malformed(reader->work);
    }
    return value;
}

static void read_point(struct ast_reader *reader, const struct json_value *location, enum origin_part part, struct point *point)
{
    const struct json_value *spelled = ast_object(reader->work, location, "spellingLoc");
    const struct json_value *expanded = ast_object(reader->work, location, "expansionLoc");
    *point = (struct point){.plain = spelled == NULL && expanded == NULL, .has_origin = spelled != NULL && expanded != NULL};
    point->origin.part = part;
    if (point->plain) {
        point->place = read_place(reader, location);
        return;
    }
    if (spelled != NULL) {
        point->origin.spelled = read_place(reader, spelled);
        point->place = point->origin.spelled;
    }
    if (expanded != NULL) {
        point->origin.expanded = read_place(reader, expanded);
        point->place = point->origin.expanded;
    }
}

static struct span span_of_place(const struct ast_place *place)
{
    return (struct span){place->has_offset, place->offset, place->offset + place->length};
}

static struct span shown_extent(const struct ast_reader *reader, const struct point *point, bool is_end)
{
    const struct ast_place *spelled = &point->origin.spelled;
    const struct ast_place *expanded = &point->origin.expanded;
    struct span hidden = {.known = false};
    if (!point->plain && !point->has_origin) {
        return hidden;
    }
    if (!text_equal(point->place.file, reader->main) || !point->place.has_offset) {
        return hidden;
    }
    if (point->plain) {
        return span_of_place(&point->place);
    }
    if (text_equal(spelled->file, reader->main) && spelled->has_offset && spelled->offset > expanded->offset) {
        return span_of_place(spelled);
    }
    struct span use = span_of_place(expanded);
    use.known = !is_end || code_call_end(reader->data, use.end, &use.end);
    return use;
}

static struct span plain_span(const struct ast_reader *reader, const struct point *begin, const struct point *end)
{
    struct span span = {begin->plain && end->plain, begin->place.offset, end->place.offset + end->place.length};
    span.known = span.known && text_equal(begin->place.file, reader->main) && text_equal(end->place.file, reader->main);
    span.known = span.known && begin->place.has_offset && end->place.has_offset && begin->place.length > 0 && end->place.length > 0;
    span.known = span.known && span.end >= span.begin;
    return span;
}

static struct span shown_span(const struct ast_reader *reader, const struct point *begin, const struct point *end)
{
    struct span first = shown_extent(reader, begin, false);
    struct span last = shown_extent(reader, end, true);
    return (struct span){first.known && last.known && last.end >= first.begin, first.begin, last.end};
}

static void keep_origin(struct ast_reader *reader, struct ast_node *node, const struct point *point)
{
    if (!point->has_origin) {
        return;
    }
    if (node->origins == NULL) {
        node->origins = arena_allocate(reader->work.arena, ORIGIN_PARTS * sizeof *node->origins);
    }
    node->origins[node->origin_count++] = point->origin;
}

static void read_location(struct ast_reader *reader, struct ast_node *node)
{
    const struct json_value *location = ast_object(reader->work, node->json, "loc");
    if (location == NULL) {
        return;
    }
    struct point point;
    read_point(reader, location, ORIGIN_LOCATION, &point);
    struct text *file = arena_allocate(reader->work.arena, sizeof *file);
    *file = point.place.file;
    node->file = file;
    node->name_in_macro = !point.plain;
    keep_origin(reader, node, &point);
}

static void keep_outside(struct ast_reader *reader, struct ast_node *node, const struct point *first, const struct point *last)
{
    const struct ast_place *begin = &first->place;
    const struct ast_place *end = &last->place;
    bool plain = first->plain && last->plain && text_equal(begin->file, end->file) && !text_equal(begin->file, reader->main);
    if (!plain || !begin->has_offset || !end->has_offset || end->length == 0 || end->offset < begin->offset) {
        return;
    }
    struct ast_place *place = arena_allocate(reader->work.arena, sizeof *place);
    *place = (struct ast_place){begin->file, true, begin->offset, end->offset + end->length - begin->offset};
    node->outside = place;
}

static void read_range(struct ast_reader *reader, struct ast_node *node)
{
    const struct json_value *range = ast_object(reader->work, node->json, "range");
    const struct json_value *begin = range == NULL ? NULL : required(reader, range, "begin");
    const struct json_value *end = begin == NULL ? NULL : required(reader, range, "end");
    if (end == NULL) {
        return;
    }
    struct point first;
    struct point last;
    read_point(reader, begin, ORIGIN_BEGIN, &first);
    read_point(reader, end, ORIGIN_END, &last);
    node->shown = shown_span(reader, &first, &last);
    node->span = plain_span(reader, &first, &last);
    if (text_is(node->kind, "IntegerLiteral")) {
        keep_outside(reader, node, &first, &last);
    }
    keep_origin(reader, node, &first);
    keep_origin(reader, node, &last);
}

void ast_range_read(struct ast_reader *reader, struct ast_node *node)
{
    read_location(reader, node);
    read_range(reader, node);
}
