#ifndef RIGOR_PO_UNQUOTE_H
#define RIGOR_PO_UNQUOTE_H

#include "po_error.h"

bool po_unquote(struct work work, const struct po_place *place, struct text token, struct buffer *out);

#endif
