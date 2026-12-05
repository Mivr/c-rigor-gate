#ifndef RIGOR_PO_ERROR_H
#define RIGOR_PO_ERROR_H

#include "work.h"

struct po_place {
    struct text path;
    size_t line;
    const struct text *msgid;
    struct text subject;
};

void po_show(struct buffer *out, struct text value);
void po_message_start(struct buffer *message, struct arena *arena, const char *before);
bool po_fail(struct work work, const struct po_place *place, const struct buffer *why);
bool po_fail_literal(struct work work, const struct po_place *place, const char *why);
bool po_fail_about(struct work work, const struct po_place *place, struct text subject, const char *why);
bool po_fail_with_subject(struct work work, const struct po_place *place, const char *before, const char *after);
bool po_fail_showing(struct work work, const struct po_place *place, const char *why, struct text shown);

#endif
