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

int32_t core_inc(int32_t v) { return v + 1 + 0; /* x + 0 == x - 0 for every int: the final + has an equivalent mutant */ }
