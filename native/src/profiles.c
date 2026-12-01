#include "profiles.h"

#include "pycheck.h"
#include "utf8.h"

const char *const profile_names[PROFILE_COUNT] = {"pure", "parser", "adapter", "concurrent", "wiring", "ui", "safety"};

struct technique {
    const char *name;
    unsigned profiles;
};

enum profile_bits {
    PROFILE_PURE = 1,
    PROFILE_PARSER = 2,
    PROFILE_ADAPTER = 4,
    PROFILE_CONCURRENT = 8,
    PROFILE_WIRING = 16,
    PROFILE_UI = 32,
    PROFILE_SAFETY = 64,
    PROFILE_EVERY = PROFILE_PURE | PROFILE_PARSER | PROFILE_ADAPTER | PROFILE_CONCURRENT | PROFILE_WIRING | PROFILE_UI | PROFILE_SAFETY
};

static const struct technique techniques_by_name[TECHNIQUE_COUNT] = {
    {"catalogue_and_layout", PROFILE_UI},
    {"cproof_no_ub", PROFILE_PARSER | PROFILE_SAFETY},
    {"cproof_safety_properties", PROFILE_SAFETY},
    {"fault_injection_sweep", PROFILE_ADAPTER | PROFILE_SAFETY},
    {"fuzz", PROFILE_PARSER},
    {"mcdc", PROFILE_SAFETY},
    {"model_or_property", PROFILE_PURE | PROFILE_PARSER | PROFILE_SAFETY},
    {"msan", PROFILE_PURE | PROFILE_PARSER | PROFILE_ADAPTER | PROFILE_CONCURRENT | PROFILE_SAFETY},
    {"mutation_zero_survivors", PROFILE_PURE | PROFILE_PARSER | PROFILE_ADAPTER | PROFILE_CONCURRENT | PROFILE_SAFETY},
    {"oracle_trace_replay", PROFILE_WIRING | PROFILE_UI},
    {"perf_class", PROFILE_PURE | PROFILE_PARSER | PROFILE_ADAPTER | PROFILE_SAFETY},
    {"pseudo_tested_zero", PROFILE_EVERY},
    {"real_os_tests", PROFILE_ADAPTER | PROFILE_CONCURRENT},
    {"structure_caps", PROFILE_EVERY},
    {"tests_release_san", PROFILE_EVERY},
    {"tsan", PROFILE_CONCURRENT | PROFILE_WIRING},
    {"whole_app_simulation", PROFILE_WIRING | PROFILE_UI | PROFILE_SAFETY},
};

bool profile_is_known(struct text name)
{
    for (size_t i = 0; i < PROFILE_COUNT; i++) {
        if (text_is(name, profile_names[i])) {
            return true;
        }
    }
    return false;
}

static unsigned profile_bit(struct text name)
{
    for (size_t i = 0; i < PROFILE_COUNT; i++) {
        if (text_is(name, profile_names[i])) {
            return 1u << i;
        }
    }
    return 0;
}

size_t profiles_techniques(const struct text *profiles, size_t count, const char **techniques)
{
    unsigned held = 0;
    for (size_t i = 0; i < count; i++) {
        held |= profile_bit(profiles[i]);
    }
    size_t found = 0;
    for (size_t i = 0; i < TECHNIQUE_COUNT; i++) {
        if ((techniques_by_name[i].profiles & held) != 0) {
            techniques[found++] = techniques_by_name[i].name;
        }
    }
    return found;
}

static const char *const integer_types[] = {"char", "signed_char", "unsigned_char", "short", "unsigned_short", "int", "unsigned_int",
                                            "long", "unsigned_long", "long_long", "unsigned_long_long", "_Bool", "enum"};
static const char *const byte_pointees[] = {"char", "unsigned_char", "signed_char", "void"};

struct tokens {
    struct text *items;
    size_t count;
};

static struct tokens split_words(struct arena *arena, struct text canonical)
{
    struct tokens found = {arena_allocate(arena, (canonical.length + 1) * sizeof *found.items), 0};
    size_t offset = 0;
    size_t start = 0;
    bool inside = false;
    while (offset <= canonical.length) {
        size_t length = 1;
        bool space = offset == canonical.length || utf8_is_python_space(utf8_decode(canonical, offset, &length));
        if (space && inside) {
            found.items[found.count].bytes = canonical.bytes + start;
            found.items[found.count++].length = offset - start;
        }
        start = inside == !space ? start : offset;
        inside = !space;
        offset += length;
    }
    return found;
}

static bool byte_pair(const struct text *first, size_t first_length, const struct text *second, size_t second_length)
{
    return first_length == 2 && text_is(first[1], "*") && pycheck_name_in(first[0], (struct name_list){byte_pointees, 4}) && second_length == 1 &&
           pycheck_name_in(second[0], (struct name_list){integer_types, 13});
}

static size_t open_index(const struct tokens *tokens)
{
    for (size_t i = 0; i < tokens->count; i++) {
        if (text_is(tokens->items[i], "(")) {
            return i;
        }
    }
    return tokens->count;
}

static bool pairs_match(const struct text *body, size_t count)
{
    size_t previous = 0;
    size_t previous_length = 0;
    size_t start = 0;
    long depth = 0;
    bool found = false;
    for (size_t i = 0; i <= count && !found; i++) {
        if (i == count || (depth == 0 && text_is(body[i], ","))) {
            found = start > 0 && byte_pair(body + previous, previous_length, body + start, i - start);
            previous = start;
            previous_length = i - start;
            start = i + 1;
            continue;
        }
        depth += (text_is(body[i], "(") ? 1 : 0) - (text_is(body[i], ")") ? 1 : 0);
    }
    return found;
}

bool profiles_byte_buffer(struct arena *arena, struct text canonical)
{
    struct tokens tokens = split_words(arena, canonical);
    size_t open = open_index(&tokens);
    if (open == tokens.count || open + 2 > tokens.count) {
        return false;
    }
    size_t count = tokens.count - open - 2;
    return count > 0 && pairs_match(tokens.items + open + 1, count);
}
