#include "lib.h"

int32_t lib_scale(int32_t a)
{
    return a < 0 ? -1 : a * 2;
}
