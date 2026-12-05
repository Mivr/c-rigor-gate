#ifndef RIGOR_TOML_NUMBER_H
#define RIGOR_TOML_NUMBER_H

#include "toml_reader.h"

bool toml_read_scalar(struct toml_reader *reader, struct json_value **value);

#endif
