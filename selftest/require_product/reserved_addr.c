#include <stdint.h>
#include "rt/require.h"
int32_t reserved_addr(int32_t x) {
    void (*check)(_Bool) = rigor_require;
    check(x > 0);
    return x;
}
