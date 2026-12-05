#ifndef RIGOR_TOML_STRING_H
#define RIGOR_TOML_STRING_H

#include "toml_reader.h"

bool toml_read_basic_string(struct toml_reader *reader, bool multiline, struct text *result);
bool toml_read_literal_string(struct toml_reader *reader, struct text *result);
bool toml_read_multiline_string(struct toml_reader *reader, bool literal, struct text *result);

#endif
