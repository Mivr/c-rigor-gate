#ifndef RIGOR_TOML_DOCUMENT_H
#define RIGOR_TOML_DOCUMENT_H

#include "pyaccess.h"
#include "toml_read.h"

bool toml_document_parse(struct pyaccess access, struct toml_input input, struct text where, struct json_value **document);

#endif
