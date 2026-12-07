#include "declared_tags.h"

#include "buffer.h"
#include "pytext.h"
#include "sites.h"

static const unsigned decimal_base = 10;

bool declared_tag_defined(const struct node *tag)
{
    if (tag->kind == KIND_ENUM) {
        return tag->inner_count > 0;
    }
    bool tagged = node_is(tag, NODE_STRUCT) || node_is(tag, NODE_UNION);
    return tag->kind == KIND_RECORD && node_is(tag, NODE_COMPLETE) && tagged;
}

const char *declared_tag_kind(const struct node *tag)
{
    if (tag->kind == KIND_ENUM) {
        return "enum";
    }
    return node_is(tag, NODE_UNION) ? "union" : "struct";
}

struct text declared_tag_keyword(const struct node *tag)
{
    if (tag->kind == KIND_ENUM) {
        return text_of("enum ");
    }
    return text_of(node_is(tag, NODE_UNION) ? "union " : "struct ");
}

static const char *layout_word(const struct node *attribute)
{
    if (attribute == NULL) {
        return NULL;
    }
    if (attribute->kind == KIND_PACKED_ATTRIBUTE) {
        return " packed";
    }
    if (attribute->kind == KIND_PACK_ATTRIBUTE) {
        return " pack(";
    }
    return attribute->kind == KIND_ALIGNED_ATTRIBUTE ? " aligned(" : NULL;
}

static void add_unknown(struct buffer *out, const struct tag_source *source, const struct node *owner)
{
    struct site site = site_of_point(source->files, &owner->location.expansion);
    buffer_add_string(out, "? ");
    buffer_add_text(out, site.file);
    buffer_add_byte(out, ':');
    buffer_add_signed(out, site.line);
}

static void add_value(struct buffer *out, const struct tag_source *source, const struct node *attribute, const struct node *owner)
{
    const struct node *value = node_first_child(attribute);
    if (value != NULL && value->value.length > 0) {
        buffer_add_text(out, value->value);
    } else {
        add_unknown(out, source, owner);
    }
    buffer_add_byte(out, ')');
}

static void add_layout(struct buffer *out, const struct tag_source *source, const struct node *owner)
{
    for (size_t i = 0; i < owner->inner_count; i++) {
        const struct node *attribute = owner->inner[i];
        const char *word = layout_word(attribute);
        if (word == NULL) {
            continue;
        }
        buffer_add_string(out, word);
        if (attribute->kind != KIND_PACKED_ATTRIBUTE) {
            add_value(out, source, attribute, owner);
        }
    }
}

static const struct node *width_of(const struct node *field)
{
    for (size_t i = 0; i < field->inner_count; i++) {
        const struct node *child = field->inner[i];
        if (child != NULL && layout_word(child) == NULL && child->value.length > 0) {
            return child;
        }
    }
    return NULL;
}

static void add_member(struct buffer *out, const struct tag_source *source, const struct node *field, struct text type)
{
    const struct node *width = width_of(field);
    buffer_add_text(out, type);
    if (field->name.length > 0) {
        buffer_add_byte(out, ' ');
        buffer_add_text(out, field->name);
    }
    if (width != NULL) {
        buffer_add_string(out, " : ");
        buffer_add_text(out, width->value);
    }
    add_layout(out, source, field);
    buffer_add_string(out, "; ");
}

static struct text plain_type(struct linked_types *types, const struct node *field)
{
    struct text type = linked_type_text(types, node_type(field));
    return type.length > 0 ? type : node_type(field);
}

static struct text record_members(const struct tag_source *source, const struct node *record);

static bool is_unnamed(struct text raw)
{
    return text_find(raw, text_of("(unnamed "), 0) < raw.length || text_find(raw, text_of("(anonymous "), 0) < raw.length;
}

static struct text member_type(const struct tag_source *source, const struct node *field, const struct node *nested)
{
    bool unnamed = nested != NULL && is_unnamed(node_type(field));
    return unnamed ? record_members(source, nested) : plain_type(source->types, field);
}

static struct text record_members(const struct tag_source *source, const struct node *record)
{
    struct buffer out;
    const struct node *nested = NULL;
    buffer_start(&out, source->types->arena);
    buffer_add_string(&out, node_is(record, NODE_UNION) ? "union { " : "struct { ");
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *child = record->inner[i];
        nested = child != NULL && child->kind == KIND_RECORD ? child : nested;
        if (child != NULL && child->kind == KIND_FIELD) {
            add_member(&out, source, child, member_type(source, child, nested));
        }
    }
    buffer_add_byte(&out, '}');
    add_layout(&out, source, record);
    return buffer_text(&out);
}

static long long parse_signed(struct text digits)
{
    bool negative = digits.length > 0 && digits.bytes[0] == '-';
    unsigned long long number = 0;
    for (size_t i = negative ? 1 : 0; i < digits.length; i++) {
        number = number * decimal_base + (unsigned long long)(digits.bytes[i] - '0');
    }
    return negative ? (long long)(0u - number) : (long long)number;
}

static long long add_enumerator(struct buffer *out, const struct node *constant, long long next)
{
    const struct node *given = node_first_child(constant);
    long long value = given != NULL && given->value.length > 0 ? parse_signed(given->value) : next;
    buffer_add_text(out, constant->name);
    buffer_add_string(out, " = ");
    buffer_add_signed(out, value);
    buffer_add_string(out, "; ");
    return value + 1;
}

static struct text enum_members(struct arena *arena, const struct node *tag)
{
    struct buffer out;
    long long next = 0;
    buffer_start(&out, arena);
    buffer_add_string(&out, "enum { ");
    for (size_t i = 0; i < tag->inner_count; i++) {
        if (tag->inner[i] != NULL && tag->inner[i]->kind == KIND_ENUMERATOR) {
            next = add_enumerator(&out, tag->inner[i], next);
        }
    }
    buffer_add_byte(&out, '}');
    return buffer_text(&out);
}

struct text declared_tag_text(const struct tag_source *source, const struct node *tag)
{
    return tag->kind == KIND_ENUM ? enum_members(source->types->arena, tag) : record_members(source, tag);
}
