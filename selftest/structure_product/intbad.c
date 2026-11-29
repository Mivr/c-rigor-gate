#include <stdint.h>
/* Plain integer types in a struct member, a file-scope object and an exported signature: three plain-integer-type findings. */
struct int_rec {
    long amount;
};

static unsigned int_limit = 3;

int32_t int_total(const struct int_rec *rec, short scale);

int32_t int_total(const struct int_rec *rec, short scale)
{
    return (int32_t)(rec->amount * scale) + (int32_t)int_limit;
}
