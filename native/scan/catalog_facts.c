#include "catalog.h"

#include <stdint.h>

static const char *const scalar_spellings[SCALAR_COUNT] = {
    "", "unsigned char", "unsigned short", "unsigned int", "unsigned long", "signed char", "short", "int", "long", "char",
};

void catalog_check_add(struct catalog_scan *scan, size_t unit, struct text expression, struct text subject)
{
    struct buffer *out = &scan->units[unit].checks;
    buffer_add_string(out, "_Static_assert(");
    buffer_add_text(out, expression);
    buffer_add_string(out, ", \"catalog: ");
    buffer_add_text(out, subject);
    buffer_add_string(out, "\");\n");
}

static void add_number(struct buffer *out, struct catalog_number number)
{
    if (number.negative && number.magnitude == (unsigned long long)INT64_MAX + 1) {
        buffer_add_string(out, "(-9223372036854775807LL - 1)");
        return;
    }
    buffer_add_string(out, number.negative ? "(-" : "(");
    buffer_add_unsigned(out, number.magnitude);
    buffer_add_string(out, number.negative ? "LL)" : "ULL)");
}

static void add_member_type(struct buffer *out, const char *type, const char *member)
{
    buffer_add_string(out, "(__typeof__(((");
    buffer_add_string(out, type);
    buffer_add_string(out, " *)0)->");
    buffer_add_string(out, member);
    buffer_add_string(out, "))");
}

static struct text value_subject(struct catalog_reader *reader, const char *member)
{
    struct buffer subject;
    buffer_start(&subject, reader->scan->work.arena);
    buffer_add_string(&subject, "value ");
    buffer_add_text(&subject, reader->object->name);
    if (reader->object->kind == OBJECT_FIELDS) {
        buffer_add_byte(&subject, '[');
        buffer_add_unsigned(&subject, reader->row);
        buffer_add_byte(&subject, ']');
    }
    buffer_add_byte(&subject, '.');
    buffer_add_string(&subject, member);
    return buffer_text(&subject);
}

void catalog_check_value(struct catalog_reader *reader, size_t member, struct catalog_number number)
{
    struct catalog_scan *scan = reader->scan;
    const char *type = catalog_type_word(reader->object->kind);
    const char *name = catalog_member_name(reader->object, member);
    struct buffer check;
    buffer_start(&check, scan->work.arena);
    add_member_type(&check, type, name);
    buffer_add_byte(&check, '(');
    buffer_add_text(&check, catalog_span_text(scan->work.arena, &scan->units[reader->object->unit].source, reader->spans[member]));
    buffer_add_string(&check, ") == ");
    add_member_type(&check, type, name);
    add_number(&check, number);
    catalog_check_add(scan, reader->object->unit, buffer_text(&check), value_subject(reader, name));
}

void catalog_check_array(struct catalog_scan *scan, const struct catalog_object *object, size_t length)
{
    static const char *const element_types[OBJECT_KINDS] = {"const ev_field", "const ev_entry", "const ev_entry *const", "const ev_catalog",
                                                            "const ev_catalog *const"};
    bool array = object->kind == OBJECT_FIELDS || object->kind == OBJECT_ENTRIES || object->kind == OBJECT_LIBRARIES;
    struct buffer check;
    buffer_start(&check, scan->work.arena);
    buffer_add_string(&check, "__builtin_types_compatible_p(__typeof__(");
    buffer_add_text(&check, object->name);
    buffer_add_string(&check, "), ");
    buffer_add_string(&check, element_types[object->kind]);
    if (array) {
        buffer_add_byte(&check, '[');
        buffer_add_unsigned(&check, length);
        buffer_add_byte(&check, ']');
    }
    buffer_add_byte(&check, ')');
    catalog_check_add(scan, object->unit, buffer_text(&check), text_concat(scan->work.arena, text_of("object "), object->name));
}

static void add_compatible(struct buffer *check, const struct catalog_shape *shape, const struct catalog_leaf *leaf, const char *spelling)
{
    buffer_add_string(check, "__builtin_types_compatible_p(__typeof__(((");
    buffer_add_text(check, shape->type);
    buffer_add_string(check, " *)0)->");
    buffer_add_text(check, leaf->path);
    buffer_add_string(check, "), ");
    buffer_add_string(check, spelling);
    if (leaf->count > 1) {
        buffer_add_byte(check, '[');
        buffer_add_unsigned(check, leaf->count);
        buffer_add_byte(check, ']');
    }
    buffer_add_byte(check, ')');
}

static void check_leaf_type(struct catalog_scan *scan, const struct catalog_shape *shape, const struct catalog_leaf *leaf)
{
    struct buffer check;
    bool wide = leaf->scalar == SCALAR_U64 || leaf->scalar == SCALAR_I64;
    buffer_start(&check, scan->work.arena);
    add_compatible(&check, shape, leaf, scalar_spellings[leaf->scalar]);
    if (wide) {
        buffer_add_string(&check, " || ");
        add_compatible(&check, shape, leaf, leaf->scalar == SCALAR_U64 ? "unsigned long long" : "long long");
    }
    struct text subject = text_concat(scan->work.arena, text_concat(scan->work.arena, text_of("type "), shape->type), text_of("."));
    catalog_check_add(scan, shape->unit, buffer_text(&check), text_concat(scan->work.arena, subject, leaf->path));
}

static void check_measure(struct catalog_scan *scan, const struct catalog_shape *shape, const char *form, size_t value)
{
    struct buffer check;
    buffer_start(&check, scan->work.arena);
    buffer_add_string(&check, form);
    buffer_add_byte(&check, '(');
    buffer_add_text(&check, shape->type);
    buffer_add_string(&check, ") == ");
    buffer_add_unsigned(&check, value);
    struct text subject = text_concat(scan->work.arena, text_of(form[0] == 's' ? "size " : "alignment "), shape->type);
    catalog_check_add(scan, shape->unit, buffer_text(&check), subject);
}

static void check_leaf_offset(struct catalog_scan *scan, const struct catalog_shape *shape, const struct catalog_leaf *leaf)
{
    struct buffer check;
    buffer_start(&check, scan->work.arena);
    buffer_add_string(&check, "__builtin_offsetof(");
    buffer_add_text(&check, shape->type);
    buffer_add_string(&check, ", ");
    buffer_add_text(&check, leaf->path);
    buffer_add_string(&check, ") == ");
    buffer_add_unsigned(&check, leaf->offset);
    struct text subject = text_concat(scan->work.arena, text_concat(scan->work.arena, text_of("offset "), shape->type), text_of("."));
    catalog_check_add(scan, shape->unit, buffer_text(&check), text_concat(scan->work.arena, subject, leaf->path));
}

void catalog_check_shape(struct catalog_scan *scan, struct catalog_shape *shape)
{
    const struct catalog_leaf *leaves = shape->leaves.items;
    if (shape->checked) {
        return;
    }
    shape->checked = true;
    check_measure(scan, shape, "sizeof", shape->size);
    check_measure(scan, shape, "_Alignof", shape->alignment);
    for (size_t i = 0; i < shape->leaves.count; i++) {
        check_leaf_offset(scan, shape, &leaves[i]);
        check_leaf_type(scan, shape, &leaves[i]);
    }
}

