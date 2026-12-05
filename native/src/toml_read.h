#ifndef RIGOR_TOML_READ_H
#define RIGOR_TOML_READ_H

#include "failure.h"
#include "json.h"

struct toml_input {
    struct text bytes;
    size_t extra_frames;
};

bool toml_parse(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);
bool toml_parse_command(struct arena *arena, struct toml_input input, struct json_value **result, struct failure *failure);
bool toml_parse_deeper(struct arena *arena, struct toml_input input, struct json_value **result, struct failure *failure);

#endif
