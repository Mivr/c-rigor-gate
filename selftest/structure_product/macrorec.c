#include <stdint.h>
#define STEP(n) macrorec((n) - 1)
int32_t macrorec(int32_t n)
{
    if (n <= 0) {
        return 0;
    }
    return STEP(n);
}
