#include <stdint.h>
int32_t nest4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    int r = 0;
    if (a) {
        if (b) {
            if (c) {
                if (d) {
                    r = 1;
                }
            }
        }
    }
    return r;
}
