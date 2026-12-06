#ifndef RIGOR_SCAN_UNIT_STRUCTURE_H
#define RIGOR_SCAN_UNIT_STRUCTURE_H

#include "conversions.h"

struct unit_request {
    struct text source_path;
    struct text include_text;
    const struct json_value *document;
    struct text defines;
    bool has_defines;
};

bool unit_structure(struct unit_scan *scan, const struct unit_request *request, struct json_value **facts);
bool scan_functions(struct unit_scan *scan, struct json_value *facts);

#endif
