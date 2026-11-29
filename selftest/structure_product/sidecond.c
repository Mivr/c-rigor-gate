#include <stdint.h>
/* An assignment inside an if condition. One side-effect-in-condition finding. */
static int next_value(const int *p)
{
    return *p;
}

int32_t first_positive(const int32_t *p)
{
    int n = 0;
    if ((n = next_value(p)) > 0) {
        return n;
    }
    return 0;
}
