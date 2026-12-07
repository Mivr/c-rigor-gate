#ifndef RIGOR_SCAN_CONTRACT_USES_H
#define RIGOR_SCAN_CONTRACT_USES_H

#include "conversions.h"

struct contract_request {
    const struct list *contract;
    const struct list *glue;
};

bool contract_uses_put(struct unit_scan *scan, const struct contract_request *request, struct json_value *facts);

#endif
