#include "type_text.h"

#include "pytext.h"
#include "regex_node.h"
#include "unicode_normal.h"
#include "utf8.h"

enum { TYPEDEF_CHAIN = 64 };

static const char *const qualifiers[] = {"static", "inline", "extern", "const", "volatile", "restrict"};

bool type_is_aggregate(struct text type)
{
    return text_starts_with(type, text_of("struct ")) || text_starts_with(type, text_of("union "));
}

bool type_names_complex(struct text type)
{
    const struct text word = text_of("complex");
    for (size_t start = 0; start + word.length <= type.length; start++) {
        size_t same = 0;
        while (same < word.length && (type.bytes[start + same] | 0x20) == word.bytes[same]) {
            same++;
        }
        if (same == word.length) {
            return true;
        }
    }
    return false;
}

static bool is_word_at(struct text value, size_t offset)
{
    size_t length = 1;
    return offset < value.length && regex_is_word(utf8_decode(value, offset, &length));
}

static bool is_word_before(struct text value, size_t offset)
{
    while (offset > 0 && ((unsigned char)value.bytes[offset - 1] & 0xC0) == 0x80) {
        offset--;
    }
    return offset > 0 && is_word_at(value, offset - 1);
}

static struct text without_word(struct arena *arena, struct text value, struct text word)
{
    struct buffer out;
    buffer_start(&out, arena);
    size_t copied = 0;
    for (size_t found = text_find(value, word, 0); found < value.length; found = text_find(value, word, found + word.length)) {
        if (!is_word_before(value, found) && !is_word_at(value, found + word.length)) {
            buffer_add(&out, value.bytes + copied, found - copied);
            copied = found + word.length;
        }
    }
    buffer_add_text(&out, text_from(value, copied));
    return pytext_strip(buffer_text(&out));
}

static struct text with_single_spaces(struct arena *arena, struct text value)
{
    struct list words = pytext_split_words(arena, value);
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < words.count; i++) {
        buffer_add_string(&out, i > 0 ? " " : "");
        buffer_add_text(&out, list_text(&words, i));
    }
    return buffer_text(&out);
}

static bool cut_parameters(struct text *type)
{
    long depth = 0;
    for (size_t i = type->length; i > 0; i--) {
        char byte = type->bytes[i - 1];
        depth += byte == ')' ? 1 : byte == '(' ? -1 : 0;
        if (depth == 0) {
            *type = pytext_strip(text_slice(*type, 0, i - 1));
            return true;
        }
    }
    return false;
}

bool type_return(struct arena *arena, struct text function_type, struct text *returned)
{
    struct text type = pytext_strip(function_type);
    if (!text_ends_with(type, text_of(")")) || !cut_parameters(&type)) {
        return false;
    }
    for (size_t i = 0; i < sizeof qualifiers / sizeof qualifiers[0]; i++) {
        type = without_word(arena, type, text_of(qualifiers[i]));
    }
    *returned = with_single_spaces(arena, type);
    return returned->length > 0 && !text_contains(*returned, "(");
}

static struct text typedef_of(const struct json_value *typedefs, struct text name)
{
    const struct json_value *kind = json_get(typedefs, name);
    return kind == NULL ? text_of("complex") : kind->string;
}

static bool is_record_through(const struct json_value *typedefs, struct text name)
{
    for (size_t link = 0; link < TYPEDEF_CHAIN; link++) {
        name = typedef_of(typedefs, name);
        if (text_is(name, "record") || text_is(name, "complex")) {
            return text_is(name, "record");
        }
    }
    return false;
}

static bool is_identifier(struct text value)
{
    bool letter = value.length > 0 && (unsigned char)value.bytes[0] < 0x80 && !(value.bytes[0] >= '0' && value.bytes[0] <= '9');
    for (size_t offset = 0; letter && offset < value.length;) {
        size_t length = 1;
        utf8_decode(value, offset, &length);
        letter = is_word_at(value, offset);
        offset += length;
    }
    return letter;
}

enum return_class type_return_class(struct arena *arena, struct text function_type, const struct json_value *typedefs)
{
    struct text type;
    if (!type_return(arena, function_type, &type) || type_names_complex(type)) {
        return RETURNS_UNKNOWN;
    }
    if (type_is_aggregate(type)) {
        return RETURNS_STRUCT;
    }
    if (is_identifier(type)) {
        if (is_record_through(typedefs, type)) {
            return RETURNS_STRUCT;
        }
        const struct json_value *kind = json_get(typedefs, type);
        if (kind != NULL && text_is(kind->string, "complex")) {
            return RETURNS_UNKNOWN;
        }
    }
    return text_is(type, "void") ? RETURNS_VOID : RETURNS_SCALAR;
}

static size_t skip_spaces(struct text value, size_t offset)
{
    size_t length = 1;
    while (offset < value.length && unicode_is_space(utf8_decode(value, offset, &length))) {
        offset += length;
    }
    return offset;
}

static bool take(struct text value, size_t *offset, struct text wanted)
{
    if (!text_starts_with(text_from(value, *offset), wanted)) {
        return false;
    }
    *offset = skip_spaces(value, *offset + wanted.length);
    return true;
}

static bool take_type(struct text value, size_t *offset, struct text type)
{
    size_t start = 0;
    while (start < type.length) {
        size_t end = text_find(type, text_of(" "), start);
        struct text word = text_slice(type, start, end);
        size_t after = *offset + word.length;
        if (!take(value, offset, word) || (end < type.length && *offset == after)) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

bool type_is_empty_record(struct text expression, struct text type)
{
    size_t offset = 0;
    if (!take(expression, &offset, text_of("(")) || !take_type(expression, &offset, type)) {
        return false;
    }
    if (!take(expression, &offset, text_of(")")) || !take(expression, &offset, text_of("{"))) {
        return false;
    }
    take(expression, &offset, text_of("0"));
    return offset < expression.length && expression.bytes[offset] == '}' && offset + 1 == expression.length;
}
