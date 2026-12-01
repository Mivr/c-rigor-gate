#include "keys.h"

#include "mbedtls/cipher.h"

size_t keys_bits(int32_t wide)
{
    const mbedtls_cipher_info_t *info = mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_128_GCM);
    if (wide != 0) {
        info = mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_256_GCM);
    }
    return mbedtls_cipher_info_get_key_bitlen(info);
}
