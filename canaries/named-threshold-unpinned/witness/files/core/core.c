#include "core.h"

int32_t core_add(int32_t a, int32_t b) { return a + b; }

int32_t core_sign(int32_t value) {
    if (value < 0) {
        return -1;
    }
    if (value > 0) {
        return 1;
    }
    return 0;
}

enum { CORE_LIMIT = 100 };

int32_t core_limit(void) {
    return CORE_LIMIT;
}
