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

int32_t core_pos(int32_t value) {
    if (value > 0) {
        return 1;
    }
    return 0;
}
