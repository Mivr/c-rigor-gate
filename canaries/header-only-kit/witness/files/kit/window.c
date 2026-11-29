#include "window.h"

int32_t in_window(int32_t x, int32_t lo, int32_t hi)
{
    return x >= lo && x <= hi;
}
