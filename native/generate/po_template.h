#ifndef RIGOR_PO_TEMPLATE_H
#define RIGOR_PO_TEMPLATE_H

#include "po_error.h"

bool po_count_arguments(struct work work, const struct po_place *place, struct text msgid, size_t *count);
bool po_check_translation(struct work work, const struct po_place *place, struct text msgid, struct text translation);

#endif
