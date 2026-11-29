#include <stdint.h>
/* Two side effects in one full expression: an element is assigned and a counter incremented. One multiple-side-effects finding. */
int32_t fill_one(int32_t *a, int32_t j)
{
    int i = 0;
    a[j] = i++;
    return i;
}
