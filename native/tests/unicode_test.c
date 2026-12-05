#include "pyname.h"
#include "unicode_classes.h"
#include "unicode_normal.h"
#include "unicode_printable.h"
#include "unicode_table.h"
#include "vectors.h"

#include <stdlib.h>
#include <string.h>

enum unicode_mode { MODE_NFC, MODE_NFKC, MODE_CASEFOLD, MODE_LOWER, MODE_DECIMAL, MODE_COMBINING, MODE_FIRST_PREDICATE };

struct predicate {
    const char *name;
    bool (*holds)(unsigned long code_point);
};

static const char *const mode_names[] = {"nfc", "nfkc", "casefold", "lower", "decimal", "combining"};

static struct arena sigma_words;

static bool ends_sigma(unsigned long before, unsigned long code_point)
{
    unsigned long word[] = {before, code_point, 0x3A3};
    struct code_points lowered = unicode_lower(&sigma_words, (struct code_points){word, 3});
    return lowered.items[lowered.count - 1] == 0x3C2;
}

static bool ends_sigma_after_letter(unsigned long code_point)
{
    return ends_sigma('A', code_point);
}

static bool ends_sigma_itself(unsigned long code_point)
{
    return ends_sigma('!', code_point);
}

static const struct predicate predicates[] = {
    {"xid_start", unicode_is_xid_start},
    {"xid_continue", unicode_is_xid_continue},
    {"upper", unicode_is_upper},
    {"digit", unicode_is_digit},
    {"alnum", unicode_is_alnum},
    {"space", unicode_is_space},
    {"printable", unicode_is_printable},
    {"alphabetic", unicode_is_alphabetic},
    {"lowercase", unicode_is_lowercase},
    {"uppercase", unicode_is_uppercase},
    {"sigma_after_letter", ends_sigma_after_letter},
    {"sigma_itself", ends_sigma_itself},
};

enum { SOILED_SIZE = 1 << 16, SOILED_BYTE = 0xA5 };

enum { PREDICATE_COUNT = sizeof predicates / sizeof predicates[0], MODE_UNKNOWN = MODE_FIRST_PREDICATE + PREDICATE_COUNT };

static struct text split_at(struct text *rest, char separator)
{
    const char *found = memchr(rest->bytes, separator, rest->length);
    size_t length = found == NULL ? rest->length : (size_t)(found - rest->bytes);
    struct text piece = {rest->bytes, length};
    size_t skip = found == NULL ? length : length + 1;
    rest->bytes += skip;
    rest->length -= skip;
    return piece;
}

static unsigned long hex_number(struct text word)
{
    unsigned long number = 0;
    for (size_t i = 0; i < word.length; i++) {
        char digit = word.bytes[i];
        unsigned long value = digit <= '9' ? (unsigned long)(digit - '0') : (unsigned long)(digit - 'A' + 10);
        number = number * 16 + value;
    }
    return number;
}

static struct code_points parse_code_points(struct arena *arena, struct text spaced)
{
    size_t count = 0;
    for (size_t i = 0; i < spaced.length; i++) {
        count += spaced.bytes[i] == ' ' ? 1 : 0;
    }
    struct code_points parsed = {arena_allocate(arena, (count + 2) * sizeof *parsed.items), 0};
    struct text rest = spaced;
    while (rest.length > 0) {
        parsed.items[parsed.count] = hex_number(split_at(&rest, ' '));
        parsed.count++;
    }
    return parsed;
}

static struct json_value *integers(struct arena *arena, struct code_points values)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < values.count; i++) {
        json_append(arena, array, json_integer(arena, (long long)values.items[i]));
    }
    return array;
}

static unsigned long digit_or_itself(unsigned long code_point)
{
    int digit = unicode_decimal_digit(code_point);
    return digit < 0 ? code_point : (unsigned long)digit;
}

static unsigned long class_or_itself(unsigned long code_point)
{
    unsigned int combining_class = unicode_combining_class(code_point);
    return combining_class == 0 ? code_point : combining_class;
}

static struct code_points replaced(struct arena *arena, unsigned mode, struct code_points input)
{
    struct code_points output = {arena_allocate(arena, (input.count + 1) * sizeof *output.items), input.count};
    for (size_t i = 0; i < input.count; i++) {
        output.items[i] = mode == MODE_DECIMAL ? digit_or_itself(input.items[i]) : class_or_itself(input.items[i]);
    }
    return output;
}

static struct code_points transform(struct arena *arena, unsigned mode, struct code_points input)
{
    if (mode == MODE_CASEFOLD || mode == MODE_LOWER) {
        return mode == MODE_CASEFOLD ? unicode_casefold(arena, input) : unicode_lower(arena, input);
    }
    return mode == MODE_NFC || mode == MODE_NFKC ? unicode_normalize(arena, input, mode == MODE_NFKC) : replaced(arena, mode, input);
}

static struct json_value *normalized(struct arena *arena, unsigned mode, struct code_points input)
{
    struct arena soiled;
    arena_open(&soiled);
    unsigned char *spoil = arena_allocate(&soiled, SOILED_SIZE);
    memset(spoil, SOILED_BYTE, SOILED_SIZE);
    arena_resize(&soiled, spoil, SOILED_SIZE, 0);
    struct code_points exact = {malloc(input.count * sizeof *input.items), input.count};
    if (exact.items == NULL) {
        abort();
    }
    memcpy(exact.items, input.items, input.count * sizeof *input.items);
    struct json_value *result = integers(arena, unicode_normalize(&soiled, exact, mode == MODE_NFKC));
    free(exact.items);
    arena_close(&soiled);
    return result;
}

static struct json_value *string_result(struct arena *arena, unsigned mode, struct code_points input)
{
    if (mode == MODE_NFC || mode == MODE_NFKC) {
        return normalized(arena, mode, input);
    }
    if (mode < MODE_FIRST_PREDICATE) {
        return integers(arena, transform(arena, mode, input));
    }
    struct json_value *array = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < input.count; i++) {
        json_append(arena, array, json_boolean(arena, predicates[mode - MODE_FIRST_PREDICATE].holds(input.items[i])));
    }
    return array;
}

static struct json_value *strings_result(struct arena *arena, unsigned mode, struct text rest)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    size_t count = 1;
    for (size_t i = 0; i < rest.length; i++) {
        count += rest.bytes[i] == ';' ? 1 : 0;
    }
    for (size_t i = 0; i < count; i++) {
        struct code_points input = parse_code_points(arena, split_at(&rest, ';'));
        json_append(arena, array, string_result(arena, mode, input));
    }
    return array;
}

static void add_change(struct arena *arena, struct json_value *array, unsigned long code_point, struct code_points output)
{
    struct json_value *entry = json_new(arena, JSON_ARRAY);
    json_append(arena, entry, json_integer(arena, (long long)code_point));
    json_append(arena, entry, integers(arena, output));
    json_append(arena, array, entry);
}

static struct json_value *changed_code_points(struct arena *arena, unsigned mode, unsigned long first, unsigned long last)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    struct arena scratch;
    arena_open(&scratch);
    for (unsigned long code_point = first; code_point <= last; code_point++) {
        unsigned long single = code_point;
        struct code_points input = {&single, 1};
        struct code_points output = transform(&scratch, mode, input);
        if (output.count != 1 || output.items[0] != code_point) {
            add_change(arena, array, code_point, output);
        }
    }
    arena_close(&scratch);
    return array;
}

static void add_range(struct arena *arena, struct json_value *array, unsigned long first, unsigned long last)
{
    struct json_value *range = json_new(arena, JSON_ARRAY);
    json_append(arena, range, json_integer(arena, (long long)first));
    json_append(arena, range, json_integer(arena, (long long)last));
    json_append(arena, array, range);
}

static struct json_value *true_ranges(struct arena *arena, unsigned mode, unsigned long first, unsigned long last)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    unsigned long start = first;
    bool inside = false;
    for (unsigned long code_point = first; code_point <= last + 1; code_point++) {
        bool now = code_point <= last && predicates[mode - MODE_FIRST_PREDICATE].holds(code_point);
        if (now && !inside) {
            start = code_point;
        }
        if (!now && inside) {
            add_range(arena, array, start, code_point - 1);
        }
        inside = now;
    }
    return array;
}

static struct json_value *block_result(struct arena *arena, unsigned mode, struct text rest)
{
    unsigned long first = hex_number(split_at(&rest, ' '));
    unsigned long last = hex_number(rest);
    if (mode < MODE_FIRST_PREDICATE) {
        return changed_code_points(arena, mode, first, last);
    }
    return true_ranges(arena, mode, first, last);
}

static unsigned mode_of(struct text name)
{
    for (unsigned i = 0; i < MODE_UNKNOWN; i++) {
        if (text_is(name, i < MODE_FIRST_PREDICATE ? mode_names[i] : predicates[i - MODE_FIRST_PREDICATE].name)) {
            return i;
        }
    }
    return MODE_UNKNOWN;
}

static struct json_value *names(struct arena *arena)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    size_t count = 0;
    const struct py_named_character *characters = py_named_characters(&count);
    for (size_t i = 0; i < count; i++) {
        struct json_value *entry = json_new(arena, JSON_ARRAY);
        unsigned long code_point = 0;
        enum py_name_lookup found = py_name_lookup(text_of(characters[i].name), &code_point);
        json_append(arena, entry, json_string(arena, text_of(characters[i].name)));
        json_append(arena, entry, json_integer(arena, found == PY_NAME_FOUND ? (long long)code_point : -1));
        json_append(arena, array, entry);
    }
    return array;
}

static bool judge_vector(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct text rest = input;
    struct text name = split_at(&rest, '\0');
    struct text suffix = text_of("_block");
    bool block = name.length > suffix.length && memcmp(name.bytes + name.length - suffix.length, suffix.bytes, suffix.length) == 0;
    struct text base = {name.bytes, block ? name.length - suffix.length : name.length};
    unsigned mode = mode_of(base);
    if (text_is(input, "names")) {
        *result = names(arena);
        return true;
    }
    if (mode == MODE_UNKNOWN) {
        return failure_raise(failure, "error", text_of("unknown mode"));
    }
    *result = block ? block_result(arena, mode, rest) : strings_result(arena, mode, rest);
    arena_close(&sigma_words);
    return true;
}

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "unicode_vectors.txt", judge_vector);
}
