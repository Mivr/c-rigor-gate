#ifndef RIGOR_JSON_RECENT_H
#define RIGOR_JSON_RECENT_H

#include "json.h"

struct json_value **json_recent_open(struct arena *arena);
struct json_value *json_recent_value(struct arena *arena, struct json_value **recent, struct json_value *value);

#endif
