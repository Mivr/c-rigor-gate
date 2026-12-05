#ifndef RIGOR_SCAN_CALLEE_SOURCE_H
#define RIGOR_SCAN_CALLEE_SOURCE_H

#include "conversions.h"

void lasting_open(struct unit_scan *scan);
struct json_value *callee_source(struct unit_scan *scan, struct node *callee);
struct json_value *callback_slots(struct unit_scan *scan);
bool callee_type_is_const(const struct node *node);

#endif
