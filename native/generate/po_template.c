#include "po_template.h"

#include "utf8.h"

#include <string.h>

enum { MAX_ARGUMENTS = 10 };

struct placeholders {
    size_t uses[MAX_ARGUMENTS];
};

static char byte_at(struct text value, size_t offset)
{
    return offset < value.length ? value.bytes[offset] : '\0';
}

static bool refuse_brace(struct work work, const struct po_place *place, struct text template, size_t offset)
{
    struct buffer why;
    po_message_start(&why, work.arena, "malformed template: ");
    buffer_add_string(&why, template.bytes[offset] == '{' ? "bad '{' at offset " : "lone '}' at offset ");
    buffer_add_unsigned(&why, utf8_count_code_points(template, offset));
    return po_fail(work, place, &why);
}

static bool is_index_at(struct text template, size_t offset)
{
    char after = byte_at(template, offset + 1);
    return template.bytes[offset] == '{' && after >= '0' && after <= '9' && byte_at(template, offset + 2) == '}';
}

static bool read_placeholders(struct work work, const struct po_place *place, struct text template, struct placeholders *found)
{
    memset(found, 0, sizeof *found);
    for (size_t i = 0; i < template.length; i++) {
        char byte = template.bytes[i];
        if (byte != '{' && byte != '}') {
            continue;
        }
        bool is_index = is_index_at(template, i);
        if (byte_at(template, i + 1) != byte && !is_index) {
            return refuse_brace(work, place, template, i);
        }
        if (is_index) {
            found->uses[template.bytes[i + 1] - '0']++;
        }
        i += is_index ? 2 : 1;
    }
    return true;
}

static void add_indices(struct buffer *out, const struct placeholders *found)
{
    const char *separator = "";
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < MAX_ARGUMENTS; i++) {
        if (found->uses[i] > 0) {
            buffer_add_string(out, separator);
            buffer_add_unsigned(out, i);
            separator = ", ";
        }
    }
    buffer_add_byte(out, ']');
}

bool po_count_arguments(struct work work, const struct po_place *place, struct text msgid, size_t *count)
{
    struct placeholders found;
    if (!read_placeholders(work, place, msgid, &found)) {
        return false;
    }
    *count = 0;
    bool gap = false;
    for (size_t i = 0; i < MAX_ARGUMENTS; i++) {
        gap = gap || (found.uses[i] > 0 && *count != i);
        *count += found.uses[i] > 0 ? 1 : 0;
    }
    if (!gap) {
        return true;
    }
    struct buffer why;
    po_message_start(&why, work.arena, "placeholder indices must be exactly 0..n-1, got ");
    add_indices(&why, &found);
    return po_fail(work, place, &why);
}

static bool same_indices(const struct placeholders *left, const struct placeholders *right)
{
    for (size_t i = 0; i < MAX_ARGUMENTS; i++) {
        if ((left->uses[i] > 0) != (right->uses[i] > 0)) {
            return false;
        }
    }
    return true;
}

static bool refuse_indices(struct work work, const struct po_place *place, const struct placeholders *found, const struct placeholders *source)
{
    struct buffer why;
    po_message_start(&why, work.arena, "");
    buffer_add_text(&why, place->subject);
    buffer_add_string(&why, " uses placeholders ");
    add_indices(&why, found);
    buffer_add_string(&why, ", the source uses ");
    add_indices(&why, source);
    return po_fail(work, place, &why);
}

static bool refuse_count(struct work work, const struct po_place *place, size_t index, size_t uses)
{
    struct buffer why;
    po_message_start(&why, work.arena, "");
    buffer_add_text(&why, place->subject);
    buffer_add_string(&why, " uses {");
    buffer_add_unsigned(&why, index);
    buffer_add_string(&why, "} ");
    buffer_add_unsigned(&why, uses);
    buffer_add_string(&why, " times, the source once");
    return po_fail(work, place, &why);
}

bool po_check_translation(struct work work, const struct po_place *place, struct text msgid, struct text translation)
{
    struct placeholders source;
    struct placeholders found;
    if (!read_placeholders(work, place, msgid, &source) || !read_placeholders(work, place, translation, &found)) {
        return false;
    }
    if (!same_indices(&found, &source)) {
        return refuse_indices(work, place, &found, &source);
    }
    for (size_t i = 0; i < MAX_ARGUMENTS; i++) {
        if (source.uses[i] == 1 && found.uses[i] != 1) {
            return refuse_count(work, place, i, found.uses[i]);
        }
    }
    return true;
}
