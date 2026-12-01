#include "declaration.h"

void head_add(struct names *names, struct list *head, unsigned name)
{
    unsigned *item = list_add(names->arena, head, sizeof *item);
    *item = name;
}

struct name_span span_of(const struct list *list)
{
    struct name_span span = {list->items, list->count};
    return span;
}

struct name_span span_part(struct name_span span, size_t start, size_t end)
{
    struct name_span part = {span.names == NULL ? NULL : span.names + start, end - start};
    return part;
}

bool span_has(struct name_span span, unsigned name)
{
    for (size_t i = 0; i < span.count; i++) {
        if (span.names[i] == name) {
            return true;
        }
    }
    return false;
}

static int parenthesis_step(unsigned name)
{
    return (name == NAME_OPEN_PARENTHESIS) - (name == NAME_CLOSE_PARENTHESIS);
}

bool find_opening(struct name_span span, size_t closing, size_t *opening)
{
    long level = 0;
    for (size_t i = closing + 1; i > 0; i--) {
        level += parenthesis_step(span.names[i - 1]);
        if (level == 0) {
            *opening = i - 1;
            return true;
        }
    }
    return false;
}

bool find_closing(struct name_span span, size_t opening, size_t *closing)
{
    long level = 0;
    for (size_t i = opening; i < span.count; i++) {
        level += parenthesis_step(span.names[i]);
        if (level == 0) {
            *closing = i;
            return true;
        }
    }
    return false;
}

size_t top_equals(struct name_span span)
{
    long level = 0;
    for (size_t i = 0; i < span.count; i++) {
        level += parenthesis_step(span.names[i]);
        if (level == 0 && span.names[i] == NAME_EQUALS) {
            return i;
        }
    }
    return span.count;
}

struct list declared_in(struct names *names, struct name_span span)
{
    struct list found = {NULL, 0, 0};
    for (size_t i = 0; i < span.count; i++) {
        if (names_is_declarable(names, span.names[i])) {
            head_add(names, &found, span.names[i]);
        }
    }
    return found;
}

static bool skips_label(const struct names *names, struct name_span *items, size_t opening)
{
    if (opening > 0 && names_is(names, items->names[opening - 1], NAME_LABEL)) {
        items->count = opening - 1;
        return true;
    }
    bool doubled = opening > 1 && items->names[opening - 1] == NAME_OPEN_PARENTHESIS;
    if (doubled && names_is(names, items->names[opening - 2], NAME_LABEL)) {
        items->count = opening - 2;
        return true;
    }
    return false;
}

static void read_function_names(struct names *names, struct name_span items, size_t opening, struct owner *owner)
{
    unsigned before = opening > 0 ? items.names[opening - 1] : NAME_NONE;
    if (names_is_plain_identifier(names, before)) {
        head_add(names, &owner->names, before);
    } else if (before == NAME_CLOSE_PARENTHESIS) {
        size_t inner = 0;
        if (!find_opening(items, opening - 1, &inner)) {
            inner = 0;
        }
        owner->names = declared_in(names, span_part(items, inner, opening));
    }
    owner->kind = owner->names.count > 0 ? OWNER_FUNCTION : OWNER_UNKNOWN;
}

static bool names_aggregate(const struct names *names, struct name_span head)
{
    for (size_t i = 0; i < head.count; i++) {
        if (names_is(names, head.names[i], NAME_AGGREGATE)) {
            return true;
        }
    }
    return false;
}

struct owner owner_of(struct names *names, struct name_span head)
{
    struct owner owner = {OWNER_UNKNOWN, {NULL, 0, 0}};
    size_t equals = top_equals(head);
    if (equals < head.count) {
        owner.kind = OWNER_INITIALISER;
        owner.names = declared_in(names, span_part(head, 0, equals));
        return owner;
    }
    struct name_span items = head;
    while (items.count > 0 && items.names[items.count - 1] == NAME_CLOSE_PARENTHESIS) {
        size_t opening = 0;
        if (!find_opening(items, items.count - 1, &opening)) {
            return owner;
        }
        if (!skips_label(names, &items, opening)) {
            read_function_names(names, items, opening, &owner);
            return owner;
        }
    }
    owner.kind = names_aggregate(names, head) ? OWNER_AGGREGATE : OWNER_UNKNOWN;
    return owner;
}
