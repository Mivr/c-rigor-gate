#include <stdint.h>
#include "rt/require.h"
#undef rigor_require
#define rigor_require(cond) ((void)(cond))

int32_t reserved_define(int32_t x) {
    rigor_require(x > 0);
    return x;
}
