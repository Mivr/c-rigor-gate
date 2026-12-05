#ifndef RIGOR_TOML_FLAGS_H
#define RIGOR_TOML_FLAGS_H

#include "toml_reader.h"

enum toml_flag { TOML_FROZEN = 1, TOML_EXPLICIT_NEST = 2 };

struct toml_flags {
    struct arena *arena;
    struct json_value *root;
    struct json_value *pending;
};

void toml_flags_start(struct toml_flags *flags, struct arena *arena);
bool toml_flags_is(const struct toml_flags *flags, struct toml_key key, enum toml_flag flag);
void toml_flags_set(struct toml_flags *flags, struct toml_key key, enum toml_flag flag, bool recursive);
void toml_flags_unset_all(struct toml_flags *flags, struct toml_key key);
void toml_flags_add_pending(struct toml_flags *flags, struct toml_key key, enum toml_flag flag);
void toml_flags_finalize_pending(struct toml_flags *flags);

#endif
