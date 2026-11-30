set -eu
# #340 green control: the binary defines a macro with a name in its body before mbedTLS's bignum.h, so the second
# preprocessor run makes it inert there; bignum.h produces no such name.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require", "gate//third_party/mbedtls:mbedtls"])
BUCK
cat > app/app.c <<'C'
#define APP_WIDTH app_width
#include "mbedtls/bignum.h"
#include "rt/platform.h"

int main(void) {
    int app_width = 0;
    mbedtls_mpi value = { 0 };
    (void)value;
    return APP_WIDTH;
}
C
grep -q '^#define APP_WIDTH app_width$' app/app.c
