#include "tpw.h"

#include "mbedtls/base64.h"

size_t tpw_b64_len(size_t n)
{
    size_t olen = n;
    (void)mbedtls_base64_encode(NULL, n, &olen, NULL, n);
    return olen;
}
