#include <stdint.h>
/* Calls the builtin itself: judged as any product code is (allow_builtins), whatever it depends on. */
int32_t own_trap(int32_t x) {
    if (x == 0) {
        __builtin_trap();
    }
    return x;
}
