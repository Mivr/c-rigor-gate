#include "escape_tracker.h"

#include "escape_scope.h"

enum { LONGEST_OPERATOR = 3 };

struct statement_reader {
    struct placed_span body;
    size_t offset;
    long depth;
    long parentheses;
    bool has_parenthesis;
};

static unsigned joined_operator(struct names *names, const struct placed_name *items, size_t width)
{
    char spelling[LONGEST_OPERATOR];
    for (size_t i = 0; i < width; i++) {
        struct text part = names_spelling(names, items[i].name);
        if (part.length != 1 || names_is(names, items[i].name, NAME_IDENTIFIER)) {
            return NAME_NONE;
        }
        spelling[i] = part.bytes[0];
    }
    struct text joined = {spelling, width};
    unsigned name = names_find(names, joined);
    return names_is(names, name, NAME_OPERATOR_PAIR) ? name : NAME_NONE;
}

static size_t operator_width(struct names *names, const struct placed_name *items, size_t count, unsigned *name)
{
    for (size_t width = LONGEST_OPERATOR; width > 1; width--) {
        unsigned joined = width <= count ? joined_operator(names, items, width) : NAME_NONE;
        if (joined != NAME_NONE) {
            *name = joined;
            return width;
        }
    }
    *name = items[0].name;
    return 1;
}

static struct placed_span merge_operators(struct names *names, const struct list *body)
{
    const struct placed_name *items = body->items;
    struct placed_name *merged = arena_allocate(names->arena, (body->count + 1) * sizeof *merged);
    unsigned *spellings = arena_allocate(names->arena, (body->count + 1) * sizeof *spellings);
    struct placed_span span = {merged, {spellings, 0}};
    size_t offset = 0;
    while (offset < body->count) {
        unsigned name = NAME_NONE;
        size_t width = operator_width(names, items + offset, body->count - offset, &name);
        merged[span.names.count].name = name;
        merged[span.names.count].place = items[offset].place;
        spellings[span.names.count++] = name;
        offset += width;
    }
    return span;
}

static struct placed_span part_of(struct placed_span span, size_t start, size_t end)
{
    struct placed_span part = {span.items + start, span_part(span.names, start, end)};
    return part;
}

static void count_brackets(struct statement_reader *reader, unsigned name)
{
    long round = (name == NAME_OPEN_PARENTHESIS) - (name == NAME_CLOSE_PARENTHESIS);
    reader->parentheses += round;
    reader->depth += round + (name == NAME_OPEN_BRACKET) - (name == NAME_CLOSE_BRACKET);
    reader->has_parenthesis = reader->has_parenthesis || name == NAME_OPEN_PARENTHESIS;
}

static bool ends_statement(const struct statement_reader *reader, const struct names *names, size_t start)
{
    unsigned name = reader->body.names.names[reader->offset];
    if (reader->depth != 0) {
        return false;
    }
    bool headed = names_is(names, reader->body.names.names[start], NAME_STATEMENT_HEAD);
    bool closes_head = headed && name == NAME_CLOSE_PARENTHESIS && reader->parentheses == 0 && reader->has_parenthesis;
    bool only_word = reader->offset == start && (name == NAME_ELSE || name == NAME_DO);
    return name == NAME_SEMICOLON || closes_head || only_word;
}

static bool next_statement(struct statement_reader *reader, const struct names *names, struct placed_span *statement)
{
    size_t start = reader->offset;
    reader->parentheses = 0;
    reader->has_parenthesis = false;
    while (reader->offset < reader->body.names.count) {
        unsigned name = reader->body.names.names[reader->offset];
        if (reader->depth == 0 && (name == NAME_OPEN_BRACE || name == NAME_CLOSE_BRACE)) {
            *statement = part_of(reader->body, start, reader->offset++);
            return true;
        }
        count_brackets(reader, name);
        bool ends = ends_statement(reader, names, start);
        reader->offset++;
        if (ends) {
            size_t end = name == NAME_ELSE || name == NAME_DO ? start : reader->offset;
            *statement = part_of(reader->body, start, end);
            return true;
        }
    }
    *statement = part_of(reader->body, start, reader->offset);
    return reader->offset > start;
}

static void analyse(struct escape_tracker *tracker)
{
    struct escape_scope scope = {tracker->names, {{NULL, 0, 0}, NULL, 0}};
    struct statement_reader reader = {.body = merge_operators(tracker->names, &tracker->body)};
    struct placed_span statement;
    escape_scope_parameters(&scope, span_of(&tracker->head));
    while (next_statement(&reader, tracker->names, &statement)) {
        escape_scope_statement(&scope, statement, &tracker->found);
    }
}

static void read_file_scope(struct escape_tracker *tracker, unsigned name)
{
    if (name == NAME_OPEN_BRACE) {
        tracker->function = owner_of(tracker->names, span_of(&tracker->head)).kind == OWNER_FUNCTION;
        tracker->body.count = 0;
        tracker->depth = 1;
    } else if (name == NAME_SEMICOLON || name == NAME_CLOSE_BRACE) {
        tracker->head.count = 0;
    } else {
        head_add(tracker->names, &tracker->head, name);
    }
}

void escape_tracker_feed(struct escape_tracker *tracker, struct token token, struct place place)
{
    if (tracker->depth == 0) {
        read_file_scope(tracker, token.name);
        return;
    }
    tracker->depth += (token.name == NAME_OPEN_BRACE) - (token.name == NAME_CLOSE_BRACE);
    if (tracker->depth > 0) {
        if (tracker->function) {
            struct placed_name *item = list_add(tracker->names->arena, &tracker->body, sizeof *item);
            item->name = token.name;
            item->place = place;
        }
        return;
    }
    if (tracker->function) {
        analyse(tracker);
    }
    tracker->head.count = 0;
}
