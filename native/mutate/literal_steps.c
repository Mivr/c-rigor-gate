#include "literal_steps.h"

#include "pytext.h"

#include <string.h>

enum { LARGEST_NAMED_DIGITS = 4300 };

size_t literal_count_of(struct text value, const char *set)
{
    size_t count = 0;
    while (count < value.length && value.bytes[count] != '\0' && strchr(set, value.bytes[count]) != NULL) {
        count++;
    }
    return count;
}

bool literal_split(struct text value, struct integer_literal *literal)
{
    bool prefixed = text_starts_with(value, text_of("0x")) || text_starts_with(value, text_of("0X"));
    literal->hexadecimal = prefixed && literal_count_of(text_from(value, 2), "0123456789abcdefABCDEF") > 0;
    struct text rest = literal->hexadecimal ? text_from(value, 2) : value;
    size_t digits = literal_count_of(rest, literal->hexadecimal ? "0123456789abcdefABCDEF" : "0123456789");
    if (!literal->hexadecimal && rest.length > 0 && rest.bytes[0] == '0') {
        digits = 1;
    }
    literal->digits = text_slice(rest, 0, digits);
    literal->suffix = text_from(rest, digits);
    return digits > 0 && literal_count_of(literal->suffix, "uUlL") == literal->suffix.length;
}

struct text literal_increment(struct arena *arena, struct text digits, char last)
{
    char *next = arena_allocate(arena, digits.length + 1);
    next[0] = '0';
    for (size_t i = 0; i < digits.length; i++) {
        char digit = digits.bytes[i];
        next[i + 1] = (char)(digit >= 'A' && digit <= 'F' ? digit - 'A' + 'a' : digit);
    }
    size_t place = digits.length;
    while (next[place] == last) {
        next[place--] = '0';
    }
    next[place] = (char)(next[place] == '9' ? 'a' : next[place] + 1);
    struct text all = {next, digits.length + 1};
    return text_from(all, literal_count_of(all, "0"));
}

static struct text decrement(struct arena *arena, struct text digits, char last)
{
    char *next = arena_allocate(arena, digits.length);
    for (size_t i = 0; i < digits.length; i++) {
        char digit = digits.bytes[i];
        next[i] = (char)(digit >= 'A' && digit <= 'F' ? digit - 'A' + 'a' : digit);
    }
    size_t place = digits.length - 1;
    while (next[place] == '0') {
        next[place--] = last;
    }
    next[place] = (char)(next[place] == 'a' ? '9' : next[place] - 1);
    struct text all = {next, digits.length};
    size_t zeros = literal_count_of(all, "0");
    return text_from(all, zeros == all.length ? zeros - 1 : zeros);
}

static struct text written(struct arena *arena, const struct integer_literal *literal, struct text digits)
{
    struct text prefix = text_of(literal->hexadecimal ? "0x" : "");
    return text_concat(arena, text_concat(arena, prefix, digits), literal->suffix);
}

bool literal_named_steps(struct arena *arena, struct text value, struct named_steps *steps)
{
    struct integer_literal literal;
    if (!literal_split(value, &literal) || literal.digits.length > LARGEST_NAMED_DIGITS) {
        return false;
    }
    char last = literal.hexadecimal ? 'f' : '9';
    steps->raised = written(arena, &literal, literal_increment(arena, literal.digits, last));
    steps->lowers = literal_count_of(literal.digits, "0") < literal.digits.length;
    steps->lowered = steps->lowers ? written(arena, &literal, decrement(arena, literal.digits, last)) : text_of("");
    return true;
}
