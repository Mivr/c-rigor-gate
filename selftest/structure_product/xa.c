#include "xa.h"

/* Declared here, defined by the module xb: the cycle runs across two modules. */
int32_t xb_fn(int32_t n);

int32_t xa_fn(int32_t n)
{
    return n <= 0 ? 0 : xb_fn(n - 1);
}
