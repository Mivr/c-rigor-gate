#ifndef RIGOR_SCAN_LABELS_H
#define RIGOR_SCAN_LABELS_H

#include "work.h"

struct label_cells {
    struct text gate;
    struct text product;
};

struct text label_bind(struct arena *arena, struct text label, const struct label_cells *cells);
bool label_is_of_gate(struct text label);

#endif
