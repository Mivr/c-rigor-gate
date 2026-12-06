#ifndef RIGOR_COLLECT_HEADER_H
#define RIGOR_COLLECT_HEADER_H

#include "json.h"
#include "work.h"

bool collect_runs(struct work work, const struct json_value *paths, struct json_value *runs);
bool collect_header_mutants(struct work work, const struct json_value *manifest, const struct json_value *merged, struct json_value *report);

#endif
