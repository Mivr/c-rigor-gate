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

static bool closes_record(const struct catalog_source *source, size_t index)
{
    size_t depth = 0;
    while (index > 0) {
        depth += catalog_token_is(source, index, "}") ? 1 : 0;
        depth -= catalog_token_is(source, index, "{") ? 1 : 0;
        if (depth == 0) {
            break;
        }
        index--;
    }
    if (depth != 0 || index == 0) {
        return false;
    }
    bool tagged = catalog_token_kind_is(source, index - 1, CATALOG_NAME) && index > 1 && is_record_word(source, index - 2);
    return is_record_word(source, index - 1) || tagged;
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
