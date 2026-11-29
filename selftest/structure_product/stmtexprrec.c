#include <stdint.h>
int32_t stmtexprrec(int32_t n)
{
    return ({ int r = 0; if (n > 0) { r = stmtexprrec(n - 1); } r; });
}
