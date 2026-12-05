#ifndef RIGOR_SCAN_UNIT_FACTS_H
#define RIGOR_SCAN_UNIT_FACTS_H

#include "json.h"
#include "macro_facts.h"

bool unit_facts_add(struct collector *collector, const struct macro_rules *rules, struct json_value *unit);

#endif
