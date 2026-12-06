#ifndef RIGOR_VERDICT_CHECKS_H
#define RIGOR_VERDICT_CHECKS_H

#include "check_classes.h"

struct json_value *verdict_checks_build(struct arena *arena, const struct check_table *table, const struct gate_documents *documents,
                                        const struct json_value *gates);
struct json_value *verdict_checks_classes(struct arena *arena, const struct json_value *checks);

#endif
