#include "catalog.h"

static const char *const fixed_width_names[] = {"uint8_t", "uint16_t", "uint32_t", "uint64_t", "int8_t", "int16_t", "int32_t", "int64_t"};

static const char *const not_declaring[] = {
    "return",     "sizeof",   "case",       "_Alignof",      "alignof",      "typeof",      "__typeof__",  "__typeof",
    "_Alignas",   "alignas",  "typedef",    "struct",        "union",        "enum",        "__extension__", "goto",
    "const",      "volatile", "restrict",   "__restrict",    "__restrict__", "_Atomic",     "static",      "extern",
    "register",   "auto",     "_Thread_local", "thread_local", "inline",      "__inline",    "__inline__",  "_Noreturn",
    "__const",    "__volatile__", "typeof_unqual", "__typeof_unqual__", "_Generic", "else",  "do",
};

static bool is_one_of(struct text word, const char *const *names, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(word, names[i])) {
            return true;
        }
    }
    return false;
}

static bool is_fixed_width(struct text word)
{
    return is_one_of(word, fixed_width_names, sizeof fixed_width_names / sizeof fixed_width_names[0]);
}

static bool is_pointer_part(const struct catalog_source *source, size_t index)
{
    return catalog_token_is(source, index, "*") || catalog_token_is(source, index, "const") || catalog_token_is(source, index, "volatile") ||
           catalog_token_is(source, index, "restrict");
}

static bool is_record_word(const struct catalog_source *source, size_t index)
{
    return catalog_token_is(source, index, "struct") || catalog_token_is(source, index, "union") || catalog_token_is(source, index, "enum");
}

static const char *const decoration_words[] = {"__attribute__", "__attribute", "_Alignas", "alignas", "__declspec"};

static bool is_bracket(struct text spelling, const char *first, const char *second, const char *third)
{
    return text_is(spelling, first) || text_is(spelling, second) || text_is(spelling, third);
}

static size_t opening_before(const struct catalog_source *source, size_t close)
{
    size_t depth = 0;
    for (size_t index = close + 1; index > 0; index--) {
        struct text spelling = source->tokens[index - 1].text;
        bool opens = is_bracket(spelling, "{", "(", "[");
        depth = is_bracket(spelling, "}", ")", "]") ? depth + 1 : opens ? depth - 1 : depth;
        if (opens && depth == 0) {
            return index - 1;
        }
    }
    return source->count;
}

static size_t decoration_start(const struct catalog_source *source, size_t last)
{
    bool parenthesised = catalog_token_is(source, last, ")");
    if (!parenthesised && !catalog_token_is(source, last, "]")) {
        return source->count;
    }
    size_t open = opening_before(source, last);
    if (open == source->count || open == 0) {
        return source->count;
    }
    if (parenthesised) {
        bool named = is_one_of(source->tokens[open - 1].text, decoration_words, sizeof decoration_words / sizeof decoration_words[0]);
        return named ? open - 1 : source->count;
    }
    bool doubled = catalog_token_is(source, last, "]") && catalog_token_is(source, last - 1, "]") && catalog_token_is(source, open + 1, "[");
    return doubled ? open : source->count;
}

static size_t before_decorations(const struct catalog_source *source, size_t limit)
{
    while (limit > 0) {
        size_t start = decoration_start(source, limit - 1);
        if (start == source->count) {
            return limit;
        }
        limit = start;
    }
    return limit;
}

static size_t before_enum_base(const struct catalog_source *source, size_t limit)
{
    size_t index = limit;
    while (index > 0 && catalog_token_kind_is(source, index - 1, CATALOG_NAME) && !is_record_word(source, index - 1)) {
        index--;
    }
    bool based = index < limit && index > 0 && catalog_token_is(source, index - 1, ":");
    return based ? index - 1 : limit;
}

static bool closes_record(const struct catalog_source *source, size_t index)
{
    size_t open = opening_before(source, index);
    if (open == source->count || !catalog_token_is(source, open, "{")) {
        return false;
    }
    size_t limit = before_decorations(source, before_enum_base(source, before_decorations(source, open)));
    if (limit > 0 && catalog_token_kind_is(source, limit - 1, CATALOG_NAME) && !is_record_word(source, limit - 1)) {
        limit = before_decorations(source, limit - 1);
    }
    return limit > 0 && is_record_word(source, limit - 1);
}

static bool ends_specifiers(const struct catalog_source *source, size_t index)
{
    if (catalog_token_is(source, index, "}")) {
        return closes_record(source, index);
    }
    if (!catalog_token_kind_is(source, index, CATALOG_NAME)) {
        return false;
    }
    struct text word = source->tokens[index].text;
    bool builtin = text_starts_with(word, text_of("__builtin_"));
    return !builtin && !is_one_of(word, not_declaring, sizeof not_declaring / sizeof not_declaring[0]);
}

static bool in_typedef_list(const struct catalog_source *source, size_t index)
{
    long depth = 0;
    while (index > 0) {
        index--;
        if (catalog_token_is(source, index, ";") || catalog_token_is(source, index, "{") || catalog_token_is(source, index, "}")) {
            return false;
        }
        depth += catalog_token_is(source, index, ")") ? 1 : catalog_token_is(source, index, "(") ? -1 : 0;
        if (depth < 0) {
            return false;
        }
        if (depth == 0 && catalog_token_is(source, index, "typedef")) {
            return true;
        }
    }
    return false;
}

static bool declares_name(const struct catalog_source *source, size_t index)
{
    size_t before = index;
    while (before > 0 && is_pointer_part(source, before - 1)) {
        before--;
    }
    if (before == 0) {
        return false;
    }
    if (ends_specifiers(source, before - 1)) {
        return true;
    }
    return catalog_token_is(source, index - 1, ",") && in_typedef_list(source, index - 1);
}

void catalog_types_check(struct catalog_scan *scan, size_t unit)
{
    const struct catalog_source *source = &scan->units[unit].source;
    for (size_t index = 0; index < source->count; index++) {
        const struct catalog_token *token = &source->tokens[index];
        if (!token->system && token->kind == CATALOG_NAME && is_fixed_width(token->text) && declares_name(source, index)) {
            catalog_finding(scan, "type-redefined", token->text, text_of(""));
        }
    }
}

size_t catalog_depth_at(const struct catalog_source *source, size_t index)
{
    size_t depth = 0;
    for (size_t place = 0; place < index && place < source->count; place++) {
        const struct text spelling = source->tokens[place].text;
        bool opens = text_is(spelling, "{") || text_is(spelling, "(") || text_is(spelling, "[");
        bool closes = text_is(spelling, "}") || text_is(spelling, ")") || text_is(spelling, "]");
        depth = opens ? depth + 1 : closes && depth > 0 ? depth - 1 : depth;
    }
    return depth;
}
