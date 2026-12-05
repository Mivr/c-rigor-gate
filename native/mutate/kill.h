#ifndef RIGOR_KILL_H
#define RIGOR_KILL_H

#include "json.h"
#include "work.h"

bool kill_is_final(struct work work, const struct json_value *record, bool *kills);
bool kill_of_prior(struct work work, const char *path, struct json_value **killer);

#endif
