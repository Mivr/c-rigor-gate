#include "catalog.h"

#include <stdint.h>

static void add_constant(struct catalog_scan *scan, size_t unit, struct catalog_span member, size_t previous)
{
    struct catalog_unit *found = &scan->units[unit];
    struct catalog_constant *constant = list_add(scan->work.arena, &found->constants, sizeof *constant);
    bool valued = member.end > member.start + 2 && catalog_token_is(&found->source, member.start + 1, "=");
    bool plain = member.end == member.start + 1;
    constant->name = found->source.tokens[member.start].text;
    constant->value = valued ? (struct catalog_span){member.start + 2, member.end} : (struct catalog_span){0, 0};
    constant->previous = previous;
    constant->state = valued || plain ? CONSTANT_OPEN : CONSTANT_BROKEN;
}

static size_t read_enum(struct catalog_scan *scan, size_t unit, size_t open)
{
    const struct catalog_source *source = &scan->units[unit].source;
    size_t close = catalog_matching(source, open);
    struct list members = {NULL, 0, 0};
    catalog_split_list(scan->work.arena, source, (struct catalog_span){open + 1, close}, &members);
    const struct catalog_span *spans = members.items;
    size_t previous = SIZE_MAX;
    for (size_t i = 0; i < members.count; i++) {
        if (spans[i].end > spans[i].start && catalog_token_kind_is(source, spans[i].start, CATALOG_NAME)) {
            add_constant(scan, unit, spans[i], previous);
            previous = scan->units[unit].constants.count - 1;
        }
    }
    return close + 1;
}

static size_t enum_body(const struct catalog_source *source, size_t index)
{
    size_t place = index + 1;
    if (catalog_token_kind_is(source, place, CATALOG_NAME)) {
        place++;
    }
    return catalog_token_is(source, place, "{") ? place : 0;
}

void catalog_constants_find(struct catalog_scan *scan, size_t unit)
{
    const struct catalog_source *source = &scan->units[unit].source;
    size_t index = 0;
    while (index < source->count) {
        size_t open = catalog_token_is(source, index, "enum") ? enum_body(source, index) : 0;
        if (open > 0) {
            index = read_enum(scan, unit, open);
            continue;
        }
        bool opens = catalog_token_is(source, index, "{") || catalog_token_is(source, index, "(") || catalog_token_is(source, index, "[");
        index = opens ? catalog_matching(source, index) + 1 : index + 1;
    }
}

static size_t constant_named(const struct catalog_unit *unit, struct text name)
{
    const struct catalog_constant *constants = unit->constants.items;
    size_t found = SIZE_MAX;
    for (size_t i = 0; i < unit->constants.count; i++) {
        if (text_equal(constants[i].name, name)) {
            found = found == SIZE_MAX ? i : SIZE_MAX - 1;
        }
    }
    return found;
}

static bool settle(struct catalog_scan *scan, size_t unit, size_t index);

static bool compute(struct catalog_scan *scan, size_t unit, struct catalog_constant *constant)
{
    if (constant->value.end > constant->value.start) {
        return catalog_evaluate((struct catalog_place){scan, unit, constant->value}, &constant->number);
    }
    if (constant->previous == SIZE_MAX) {
        constant->number = (struct catalog_number){false, 0};
        return true;
    }
    size_t previous = constant->previous;
    if (!settle(scan, unit, previous)) {
        return false;
    }
    const struct catalog_constant *before = (const struct catalog_constant *)scan->units[unit].constants.items + previous;
    return catalog_number_add(&constant->number, before->number, (struct catalog_number){false, 1});
}

static bool settle(struct catalog_scan *scan, size_t unit, size_t index)
{
    struct catalog_constant *constant = (struct catalog_constant *)scan->units[unit].constants.items + index;
    if (constant->state == CONSTANT_OPEN) {
        constant->state = CONSTANT_BUSY;
        constant->state = compute(scan, unit, constant) ? CONSTANT_KNOWN : CONSTANT_BROKEN;
    }
    return constant->state == CONSTANT_KNOWN;
}

bool catalog_constant_value(struct catalog_scan *scan, size_t unit, struct text name, struct catalog_number *number)
{
    size_t index = constant_named(&scan->units[unit], name);
    if (index >= SIZE_MAX - 1 || !settle(scan, unit, index)) {
        return false;
    }
    *number = ((const struct catalog_constant *)scan->units[unit].constants.items)[index].number;
    return true;
}
