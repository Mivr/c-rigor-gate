#include <stdint.h>
int32_t selfrec(int32_t n)
{
    return n <= 0 ? 0 : selfrec(n - 1);
}
