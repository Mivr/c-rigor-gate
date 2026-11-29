#include <stdint.h>
int32_t nest5(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e)
{
    int r = 0;
    if (a) {
        if (b) {
            if (c) {
                if (d) {
                    if (e) {
                        r = 1;
                    }
                }
            }
        }
    }
    return r;
}
