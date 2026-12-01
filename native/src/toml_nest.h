#ifndef RIGOR_TOML_NEST_H
#define RIGOR_TOML_NEST_H

#include "toml_reader.h"

struct json_value *toml_nest(struct arena *arena, struct json_value *root, struct toml_key key, bool through_lists);
bool toml_append_nest(struct arena *arena, struct json_value *root, struct toml_key key);
struct toml_key toml_key_join(struct arena *arena, struct toml_key head, struct toml_key tail, size_t tail_count);

#endif
