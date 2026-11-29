/* What the rule allows: a void * context assigned to a typed pointer without a cast, casts to void * and to a byte
 * pointer. No finding. */
struct ctx {
    int n;
};

static int get(void *ctx)
{
    struct ctx *c = ctx;
    return c->n;
}

int ctx_get(int n)
{
    struct ctx c = { n };
    void *p = (void *)&c;
    unsigned char *bytes = (unsigned char *)&c;
    return get(p) + bytes[0];
}
