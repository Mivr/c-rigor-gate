#include <stdint.h>
/* What the rule allows: a void * context assigned to a typed pointer without a cast, casts to void * and to a byte
 * pointer. No finding. */
struct ctx {
    int32_t n;
};
static int get(void *ctx)
{
    struct ctx *c = ctx;
    return c->n;
}

int32_t ctx_get(int32_t n)
{
    struct ctx c = { n };
    void *p = (void *)&c;
    unsigned char *bytes = (unsigned char *)&c;
    return get(p) + bytes[0];
}
