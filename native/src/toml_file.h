#ifndef RIGOR_TOML_FILE_H
#define RIGOR_TOML_FILE_H

#include "failure.h"
#include "json.h"

struct toml_file {
    const char *path;
    const char *name;
    size_t extra_frames;
};

bool toml_file_load(struct arena *arena, const struct toml_file *file, struct json_value **document, struct failure *failure);

#endif
