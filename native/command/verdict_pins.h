#ifndef RIGOR_VERDICT_PINS_H
#define RIGOR_VERDICT_PINS_H

#include "pyaccess.h"

struct verdict_pins {
    struct json_value *buckconfig;
    struct json_value *toolchain_buck;
    struct json_value *llvm;
    struct json_value *sysroot;
    struct json_value *buck2;
};

bool verdict_pins_read(struct pyaccess access, const char *tree, const struct json_value *recorded, struct verdict_pins *pins);

#endif
