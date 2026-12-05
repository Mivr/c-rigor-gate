#ifndef RIGOR_PO_READ_H
#define RIGOR_PO_READ_H

#include "po_entries.h"

struct po_file {
    struct text name;
    struct text data;
};

bool po_read(struct work work, const struct po_file *file, struct po_entries *entries);

#endif
