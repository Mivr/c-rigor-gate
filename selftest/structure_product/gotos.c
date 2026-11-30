#include <stdint.h>
int32_t gotos(int32_t v)
{
    if (v == 1) goto done;
    if (v == 2) goto done;
    if (v == 3) goto done;
    if (v == 4) goto done;
    if (v == 5) goto done;
    v += 1;
done:
    return v;
}
