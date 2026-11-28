/* What the rule allows in a listed module: a union as the member right after an enum tag. No finding. */
#include <stdint.h>

enum kind {
    KIND_FLOAT,
    KIND_UINT
};

struct msg {
    enum kind k;
    union {
        float f;
        uint32_t u;
    } v;
};

uint32_t msg_uint(const struct msg *m)
{
    if (m->k == KIND_UINT) {
        return m->v.u;
    }
    return 0;
}
