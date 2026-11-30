set -eu
# #332 green control: a graded binary defines a constant before its toolchain includes; no toolchain header uses the name.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#define APP_WIDTH 16

#include <stdint.h>
#include <string.h>
#include "rt/platform.h"

int main(void) {
    uint16_t width = APP_WIDTH;
    return width;
}
C
grep -q '^#define APP_WIDTH 16$' app/app.c
