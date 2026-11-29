#include <stdint.h>
#include "rt/require.h"
int32_t own_header(int32_t x) {
    own_require(x > 0);
    return x;
}
