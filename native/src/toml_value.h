#ifndef RIGOR_TOML_VALUE_H
#define RIGOR_TOML_VALUE_H

#include "toml_reader.h"

bool toml_read_key(struct toml_reader *reader, struct toml_key *key);
bool toml_read_key_value(struct toml_reader *reader, struct toml_key *key, struct json_value **value);
bool toml_read_value(struct toml_reader *reader, struct json_value **value);

#endif
