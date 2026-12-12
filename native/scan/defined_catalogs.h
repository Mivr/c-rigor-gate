#ifndef RIGOR_SCAN_DEFINED_CATALOGS_H
#define RIGOR_SCAN_DEFINED_CATALOGS_H

#include "catalog_casts.h"

struct catalog_facts {
    struct json_value *catalogs;
    struct json_value *casts;
};

struct catalog_facts defined_catalogs(struct unit_scan *scan);

#endif
