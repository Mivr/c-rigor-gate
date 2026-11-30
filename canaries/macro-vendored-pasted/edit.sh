set -eu
# #340: the binary renames mbedTLS's private member before it includes bignum.h. The header builds the member's name with
# MBEDTLS_PRIVATE(s), private_##s, so no file of mbedTLS spells private_s; the product then reads private state as `s`.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require", "gate//third_party/mbedtls:mbedtls"])
BUCK
cat > app/app.c <<'C'
#define private_s s
#include "mbedtls/bignum.h"
#include "rt/platform.h"

int main(void) {
    mbedtls_mpi value = { 0 };
    return value.s;
}
C
grep -q '^#define private_s s$' app/app.c
