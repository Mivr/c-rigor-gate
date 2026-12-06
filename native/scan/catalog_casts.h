#ifndef RIGOR_SCAN_CATALOG_CASTS_H
#define RIGOR_SCAN_CATALOG_CASTS_H

#include "conversions.h"
#include "fact_rows.h"

struct catalog_uses {
    struct unit_scan *scan;
    struct fact_rows rows;
};

void catalog_uses_note(struct catalog_uses *uses, const struct node *node, bool in_catalog);

#endif
