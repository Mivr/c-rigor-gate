set -eu
# #412 green control: a product package under a top-level directory `external/` that uses the gate's mbedTLS. The library
# header mbedtls/cipher.h defines static inline functions (`mbedtls_cipher_info_get_key_bitlen`, ...); the compiler reads
# it from the gate cell's header tree (`buck-out/v2/art/gate/third_party/mbedtls/...`), so those functions are not the
# product's and are not reported. The module's own code is fully tested: the grade PASSes.
mkdir -p external/keys
cat > external/keys/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(
    name = "keys",
    srcs = ["keys.c"],
    headers = ["keys.h"],
    deps = ["gate//third_party/mbedtls:mbedtls"],
    visibility = ["PUBLIC"],
)

c_test(name = "keys_test", srcs = ["keys_test.c"], deps = [":keys"])
EOT
printf '#ifndef EXTERNAL_KEYS_H\n#define EXTERNAL_KEYS_H\n#include <stddef.h>\n#include <stdint.h>\nsize_t keys_bits(int32_t wide);\n#endif\n' > external/keys/keys.h
cat > external/keys/keys.c <<'EOT'
#include "keys.h"

#include "mbedtls/cipher.h"

size_t keys_bits(int32_t wide)
{
    mbedtls_cipher_type_t type = MBEDTLS_CIPHER_AES_128_GCM;
    if (wide != 0) {
        type = MBEDTLS_CIPHER_AES_256_GCM;
    }
    return mbedtls_cipher_info_get_key_bitlen(mbedtls_cipher_info_from_type(type));
}
EOT
cat > external/keys/keys_test.c <<'EOT'
#include "ctest/ctest.h"
#include "keys.h"

static void t_bits(ctest_t *t)
{
    CHECK_EQ_I64(t, (long long)keys_bits(0), 128);
    CHECK_EQ_I64(t, (long long)keys_bits(1), 256);
    CHECK_EQ_I64(t, (long long)keys_bits(-1), 256);
}

CTEST_SUITE("keys", { "bits", t_bits })
EOT
