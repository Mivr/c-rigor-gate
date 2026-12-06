#ifndef RIGOR_SCAN_RESERVED_MACROS_H
#define RIGOR_SCAN_RESERVED_MACROS_H

#include "json.h"
#include "unit_files.h"

bool reserved_macro_uses(struct unit_files *files, struct text defines, struct json_value *facts);

#endif
