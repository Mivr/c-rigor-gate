#include "unicode_normal.h"
#include "unicode_table.h"

static const unsigned int identifier_start_flag = 1;
static const unsigned int identifier_continue_flag = 2;
static const unsigned int alnum_flag = 4;
static const unsigned int decimal_flag = 8;
static const unsigned int space_flag = 16;
static const unsigned int upper_flag = 32;
static const unsigned int ignorable_flag = 64;
static const unsigned int cased_flag = 128;
static const unsigned int digit_flag = 256;
static const unsigned long capital_sigma = 0x3A3;

static size_t add_mapping(unsigned long *items, size_t written, unsigned long code_point, struct unicode_mapping mapping)
{
    if (mapping.count == 0) {
        items[written] = code_point;
        return written + 1;
    }
    for (size_t i = 0; i < mapping.count; i++) {
        items[written + i] = mapping.items == NULL ? mapping.single : mapping.items[i];
    }
    return written + mapping.count;
}

struct code_points unicode_casefold(struct arena *arena, struct code_points input)
{
    size_t count = 0;
    for (size_t i = 0; i < input.count; i++) {
        struct unicode_mapping mapping = unicode_folding(input.items[i]);
        count += mapping.count == 0 ? 1 : mapping.count;
    }
    struct code_points result = {arena_allocate(arena, (count + 1) * sizeof *result.items), 0};
    for (size_t i = 0; i < input.count; i++) {
        result.count = add_mapping(result.items, result.count, input.items[i], unicode_folding(input.items[i]));
    }
    return result;
}

bool unicode_is_xid_start(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & identifier_start_flag) != 0;
}

bool unicode_is_xid_continue(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & identifier_continue_flag) != 0;
}

bool unicode_is_alnum(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & alnum_flag) != 0;
}

bool unicode_is_decimal(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & decimal_flag) != 0;
}

bool unicode_is_digit(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & digit_flag) != 0;
}

int unicode_decimal_digit(unsigned long code_point)
{
    const struct unicode_range *run = unicode_identifier_run(code_point);
    return run == NULL || (run->value & decimal_flag) == 0 ? -1 : (int)((code_point - run->first) % 10);
}

bool unicode_is_space(unsigned long code_point)
{
    if (code_point < 0x80) {
        return code_point == ' ' || (code_point >= '\t' && code_point <= '\r') || (code_point >= 0x1C && code_point <= 0x1F);
    }
    return (unicode_identifier_flags(code_point) & space_flag) != 0;
}

bool unicode_is_upper(unsigned long code_point)
{
    return (unicode_identifier_flags(code_point) & upper_flag) != 0;
}

static size_t past_ignorable(struct code_points input, size_t index, bool forward)
{
    while (forward ? index < input.count : index > 0) {
        unsigned long code_point = input.items[forward ? index : index - 1];
        if ((unicode_identifier_flags(code_point) & ignorable_flag) == 0) {
            return index;
        }
        index = forward ? index + 1 : index - 1;
    }
    return index;
}

static unsigned long lower_sigma(struct code_points input, size_t index)
{
    size_t before = past_ignorable(input, index, false);
    bool final = before > 0 && (unicode_identifier_flags(input.items[before - 1]) & cased_flag) != 0;
    if (final && index + 1 < input.count) {
        size_t after = past_ignorable(input, index + 1, true);
        final = after == input.count || (unicode_identifier_flags(input.items[after]) & cased_flag) == 0;
    }
    return final ? 0x3C2 : 0x3C3;
}

struct code_points unicode_lower(struct arena *arena, struct code_points input)
{
    struct code_points result = {arena_allocate(arena, (3 * input.count + 1) * sizeof *result.items), 0};
    for (size_t i = 0; i < input.count; i++) {
        if (input.items[i] == capital_sigma) {
            result.items[result.count++] = lower_sigma(input, i);
        } else {
            result.count = add_mapping(result.items, result.count, input.items[i], unicode_lowering(input.items[i]));
        }
    }
    return result;
}
