#include "pyname.h"

#include <string.h>

static const char *const leading_jamo[] = {"G", "GG", "N", "D", "DD", "R", "M", "B", "BB", "S",
                                           "SS", "", "J", "JJ", "C", "K", "T", "P", "H"};
static const char *const vowel_jamo[] = {"A", "AE", "YA", "YAE", "EO", "E", "YEO", "YE", "O", "WA", "WAE",
                                         "OE", "YO", "U", "WEO", "WE", "WI", "YU", "EU", "YI", "I"};
static const char *const trailing_jamo[] = {"", "G", "GG", "GS", "N", "NJ", "NH", "D", "L", "LG", "LM", "LB", "LS", "LT",
                                            "LP", "LH", "M", "B", "BS", "S", "SS", "NG", "J", "C", "K", "T", "P", "H"};

struct unified_range {
    unsigned long first;
    unsigned long last;
};

static const struct unified_range unified_ranges[] = {
    {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},   {0x20000, 0x2A6DF}, {0x2A700, 0x2B739}, {0x2B740, 0x2B81D},
    {0x2B820, 0x2CEA1}, {0x2CEB0, 0x2EBE0}, {0x30000, 0x3134A}, {0x31350, 0x323AF},
};

static char upper(char letter)
{
    return letter >= 'a' && letter <= 'z' ? (char)(letter - 'a' + 'A') : letter;
}

static bool starts_folded(struct text name, const char *prefix)
{
    size_t length = strlen(prefix);
    if (name.length < length) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (upper(name.bytes[i]) != prefix[i]) {
            return false;
        }
    }
    return true;
}

static size_t find_jamo(struct text rest, const char *const *jamo, size_t count, long *index)
{
    long best_length = -1;
    *index = -1;
    for (size_t i = 0; i < count; i++) {
        long length = (long)strlen(jamo[i]);
        if (length > best_length && (size_t)length <= rest.length && memcmp(rest.bytes, jamo[i], (size_t)length) == 0) {
            best_length = length;
            *index = (long)i;
        }
    }
    return best_length < 0 ? 0 : (size_t)best_length;
}

static enum py_name_lookup hangul(struct text rest, unsigned long *code_point)
{
    long found[3];
    const char *const *tables[3] = {leading_jamo, vowel_jamo, trailing_jamo};
    const size_t counts[3] = {19, 21, 28};
    for (size_t i = 0; i < 3; i++) {
        size_t length = find_jamo(rest, tables[i], counts[i], &found[i]);
        rest.bytes += length;
        rest.length -= length;
    }
    if (found[0] < 0 || found[1] < 0 || found[2] < 0 || rest.length != 0) {
        return PY_NAME_UNKNOWN;
    }
    *code_point = 0xAC00 + ((unsigned long)found[0] * 21 + (unsigned long)found[1]) * 28 + (unsigned long)found[2];
    return PY_NAME_FOUND;
}

static int hex_value(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    return digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
}

static enum py_name_lookup ideograph(struct text rest, unsigned long *code_point)
{
    unsigned long value = 0;
    if (rest.length != 4 && rest.length != 5) {
        return PY_NAME_UNKNOWN;
    }
    for (size_t i = 0; i < rest.length; i++) {
        int digit = hex_value(rest.bytes[i]);
        if (digit < 0) {
            return PY_NAME_UNKNOWN;
        }
        value = value * 16 + (unsigned long)digit;
    }
    for (size_t i = 0; i < sizeof unified_ranges / sizeof unified_ranges[0]; i++) {
        if (value >= unified_ranges[i].first && value <= unified_ranges[i].last) {
            *code_point = value;
            return PY_NAME_FOUND;
        }
    }
    return PY_NAME_UNKNOWN;
}

static bool name_character(char letter)
{
    return (letter >= 'A' && letter <= 'Z') || (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') ||
           letter == ' ' || letter == '-';
}

static int compare_folded(struct text name, const char *entry)
{
    size_t length = strlen(entry);
    for (size_t i = 0; i < name.length && i < length; i++) {
        if (upper(name.bytes[i]) != entry[i]) {
            return (unsigned char)upper(name.bytes[i]) < (unsigned char)entry[i] ? -1 : 1;
        }
    }
    return name.length == length ? 0 : (name.length < length ? -1 : 1);
}

static enum py_name_lookup table_lookup(struct text name, unsigned long *code_point)
{
    size_t count = 0;
    const struct py_named_character *table = py_named_characters(&count);
    size_t low = 0;
    size_t high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = compare_folded(name, table[middle].name);
        if (order == 0) {
            *code_point = table[middle].code_point;
            return PY_NAME_FOUND;
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    return PY_NAME_UNDECIDED;
}

enum py_name_lookup py_name_lookup(struct text name, unsigned long *code_point)
{
    if (text_starts_with(name, text_of("HANGUL SYLLABLE "))) {
        struct text rest = {name.bytes + 16, name.length - 16};
        return hangul(rest, code_point);
    }
    if (text_starts_with(name, text_of("CJK UNIFIED IDEOGRAPH-"))) {
        struct text rest = {name.bytes + 22, name.length - 22};
        return ideograph(rest, code_point);
    }
    if (starts_folded(name, "HANGUL SYLLABLE ") || starts_folded(name, "CJK UNIFIED IDEOGRAPH-")) {
        return PY_NAME_UNKNOWN;
    }
    for (size_t i = 0; i < name.length; i++) {
        if (!name_character(name.bytes[i])) {
            return PY_NAME_UNKNOWN;
        }
    }
    return table_lookup(name, code_point);
}
