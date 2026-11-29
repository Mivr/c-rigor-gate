#include <stdint.h>
/* Depends on another gate target (gate//ctest:perf): not allowed, only gate//rt:require is. */
int32_t bad_dep(int32_t x) {
    return x + 1;
}
