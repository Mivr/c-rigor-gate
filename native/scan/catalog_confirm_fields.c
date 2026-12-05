#include "catalog_confirm.h"

#include "pytext.h"

struct integer_type {
    const char *name;
    const char *first;
    const char *second;
};

static const struct integer_type integer_types[] = {
    {"uint8_t", "unsigned char", NULL},   {"int8_t", "signed char", NULL}, {"uint16_t", "unsigned short", NULL},
    {"int16_t", "short", NULL},           {"uint32_t", "unsigned int", NULL}, {"int32_t", "int", NULL},
    {"uint64_t", "unsigned long", "unsigned long long"}, {"int64_t", "long", "long long"},
};

struct member {
    struct text type;
    struct text name;
    struct text field;
    size_t depth;
};

struct label {
    const char *what;
    struct text name;
};

static struct text joined(struct arena *arena, const char *const *pieces, size_t count, const struct text *values)
{
    struct buffer text;
    buffer_start(&text, arena);
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(&text, pieces[i]);
        if (i < count - 1) {
            buffer_add_text(&text, values[i]);
        }
    }
    return buffer_text(&text);
}

static struct text number_text(struct arena *arena, unsigned long long value)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_unsigned(&text, value);
    return buffer_text(&text);
}

static struct text access_of(struct confirm *confirm, const struct member *member, size_t zeros)
{
    const char *const pieces[] = {"((", " *)0)->", ""};
    const struct text values[] = {member->type, member->field};
    struct text access = joined(confirm->arena, pieces, 3, values);
    for (size_t i = 0; i < member->depth + zeros; i++) {
        access = text_concat(confirm->arena, access, text_of("[0]"));
    }
    return access;
}

static void assert_equal(struct confirm *confirm, struct text left, unsigned long long right, struct label label)
{
    const char *const pieces[] = {"", " == ", ""};
    const struct text values[] = {left, number_text(confirm->arena, right)};
    confirm_assert(confirm, joined(confirm->arena, pieces, 3, values), label.what, label.name);
}

static void assert_size(struct confirm *confirm, struct text expression, unsigned long long size, struct text name)
{
    const char *const pieces[] = {"sizeof(", ")"};
    assert_equal(confirm, joined(confirm->arena, pieces, 2, &expression), size, (struct label){"size", name});
}

static const struct integer_type *integer_named(struct text name)
{
    for (size_t i = 0; i < sizeof integer_types / sizeof integer_types[0]; i++) {
        if (text_is(name, integer_types[i].name)) {
            return &integer_types[i];
        }
    }
    return NULL;
}

static void assert_integer(struct confirm *confirm, struct text element, struct text spelled, struct text name)
{
    const struct integer_type *type = integer_named(spelled);
    if (type == NULL) {
        confirm->broken = true;
        return;
    }
    const char *const pieces[] = {"__builtin_types_compatible_p(__typeof__(", "), ", ")"};
    struct text values[] = {element, text_of(type->first)};
    struct text check = joined(confirm->arena, pieces, 3, values);
    if (type->second != NULL) {
        values[1] = text_of(type->second);
        check = text_concat(confirm->arena, check, text_concat(confirm->arena, text_of(" || "), joined(confirm->arena, pieces, 3, values)));
    }
    confirm_assert(confirm, check, "type", name);
}

static unsigned long long decimal_of(struct text digits)
{
    enum { DECIMAL_BASE = 10 };
    unsigned long long value = 0;
    for (size_t i = 0; i < digits.length && digits.bytes[i] >= '0' && digits.bytes[i] <= '9'; i++) {
        value = value * DECIMAL_BASE + (unsigned long long)(digits.bytes[i] - '0');
    }
    return value;
}

static void assert_dimensions(struct confirm *confirm, const struct member *member, struct text spelling, size_t size)
{
    size_t open = text_find(spelling, text_of("["), 0);
    struct text element = text_slice(spelling, 0, open);
    size_t zeros = 0;
    while (open < spelling.length) {
        size_t close = text_find(spelling, text_of("]"), open);
        unsigned long long dimension = decimal_of(text_slice(spelling, open + 1, close));
        size = dimension == 0 ? 0 : size / (size_t)dimension;
        zeros++;
        assert_size(confirm, access_of(confirm, member, zeros), size, member->name);
        open = close + 1;
    }
    assert_integer(confirm, access_of(confirm, member, zeros), element, member->name);
}

static void assert_offset(struct confirm *confirm, const struct member *member, long long offset)
{
    const char *const pieces[] = {"__builtin_offsetof(", ", ", ")"};
    const struct text values[] = {member->type, member->field};
    assert_equal(confirm, joined(confirm->arena, pieces, 3, values), (unsigned long long)offset, (struct label){"offset", member->name});
}

void confirm_fields(struct confirm *confirm, struct confirm_layout layout, const struct json_value *fields)
{
    for (size_t i = 0; fields != NULL && i < fields->count; i++) {
        struct member member = {layout.type, text_concat(confirm->arena, layout.owner, text_of(".")), confirm_string(confirm, fields->items[i], "name"), 0};
        member.name = text_concat(confirm->arena, member.name, member.field);
        long long size = confirm_integer(confirm, fields->items[i], "size");
        assert_offset(confirm, &member, confirm_integer(confirm, fields->items[i], "offset"));
        assert_size(confirm, access_of(confirm, &member, 0), (unsigned long long)size, member.name);
        assert_dimensions(confirm, &member, confirm_string(confirm, fields->items[i], "type"), (size_t)size);
    }
}

void confirm_tail(struct confirm *confirm, struct confirm_layout layout, const struct json_value *tail, struct text record)
{
    struct member member = {layout.type, text_concat(confirm->arena, layout.owner, text_of(".")), confirm_string(confirm, tail, "name"), 0};
    member.name = text_concat(confirm->arena, member.name, member.field);
    long long element_size = confirm_integer(confirm, tail, "element_size");
    assert_offset(confirm, &member, confirm_integer(confirm, tail, "offset"));
    assert_size(confirm, access_of(confirm, &member, 1), (unsigned long long)element_size, member.name);
    member.depth = 1;
    if (record.length == 0) {
        assert_dimensions(confirm, &member, confirm_string(confirm, tail, "type"), (size_t)element_size);
        return;
    }
    const char *const pieces[] = {"__builtin_types_compatible_p(__typeof__(", "), ", ")"};
    const struct text values[] = {access_of(confirm, &member, 0), record};
    confirm_assert(confirm, joined(confirm->arena, pieces, 3, values), "type", member.name);
}
