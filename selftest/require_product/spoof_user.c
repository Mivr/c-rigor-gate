#include <stdint.h>
#include "selftest/scratch_rq/root/rt/spoof.h"
int32_t spoof_user(int32_t x) {
    rigor_require(x > 0);
    return x + spoof();
}
