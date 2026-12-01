#include "po_error.h"

#include "report.h"

void po_show(struct buffer *out, struct text value)
{
    buffer_add_byte(out, '"');
    for (size_t i = 0; i < value.length; i++) {
        char byte = value.bytes[i];
        if (byte == '\\' || byte == '"') {
            buffer_add_byte(out, '\\');
            buffer_add_byte(out, byte);
        } else if (byte == '\n' || byte == '\t') {
            buffer_add_string(out, byte == '\n' ? "\\n" : "\\t");
        } else {
            buffer_add_byte(out, byte);
        }
    }
    buffer_add_byte(out, '"');
}

void po_message_start(struct buffer *message, struct arena *arena, const char *before)
{
    buffer_start(message, arena);
    buffer_add_string(message, before);
}

bool po_fail(struct work work, const struct po_place *place, const struct buffer *why)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_text(&message, place->path);
    if (place->line > 0) {
        buffer_add_byte(&message, ':');
        buffer_add_unsigned(&message, place->line);
    }
    buffer_add_string(&message, ": ");
    if (place->msgid != NULL) {
        buffer_add_string(&message, "msgid ");
        po_show(&message, *place->msgid);
        buffer_add_string(&message, ": ");
    }
    buffer_add_text(&message, buffer_text(why));
    return report_refuse(work.failure, &message);
}

bool po_fail_literal(struct work work, const struct po_place *place, const char *why)
{
    struct buffer message;
    po_message_start(&message, work.arena, why);
    return po_fail(work, place, &message);
}

bool po_fail_about(struct work work, const struct po_place *place, struct text subject, const char *why)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_text(&message, subject);
    buffer_add_string(&message, why);
    return po_fail(work, place, &message);
}

bool po_fail_showing(struct work work, const struct po_place *place, const char *why, struct text shown)
{
    struct buffer message;
    po_message_start(&message, work.arena, why);
    po_show(&message, shown);
    return po_fail(work, place, &message);
}

bool po_fail_with_subject(struct work work, const struct po_place *place, const char *before, const char *after)
{
    struct buffer message;
    po_message_start(&message, work.arena, before);
    buffer_add_text(&message, place->subject);
    buffer_add_string(&message, after);
    return po_fail(work, place, &message);
}
