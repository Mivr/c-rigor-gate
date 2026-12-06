#ifndef RIGOR_SCAN_UNIT_STRUCTURE_H
#define RIGOR_SCAN_UNIT_STRUCTURE_H

#include "contract_uses.h"

struct unit_request {
    struct text source_path;
    struct text include_text;
    const struct json_value *document;
    struct contract_request contract;
};

bool unit_structure(struct unit_scan *scan, const struct unit_request *request, struct json_value **facts);
bool scan_functions(struct unit_scan *scan, struct json_value *facts);
struct json_value *declared_links(struct unit_scan *scan);

#endif
