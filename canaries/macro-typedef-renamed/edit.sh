set -eu
# #325: a graded binary renames a type a toolchain header declares. `uint16_t` stands for `uint8_t` from here on, so
# every width the product writes as `uint16_t` is 8 bits; the name is no keyword, no reserved name, no toolchain macro.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#include <stdint.h>
#include "rt/platform.h"

#define uint16_t uint8_t

int main(void) {
    uint16_t width = 0;
    return width;
}
C
grep -q '^#define uint16_t uint8_t$' app/app.c
