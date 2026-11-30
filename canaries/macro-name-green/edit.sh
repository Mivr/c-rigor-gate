set -eu
# #325 green control: a graded binary defines a macro whose name no toolchain or gate header declares.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#include <stdint.h>
#include "rt/platform.h"

#define APP_WIDTH 16

int main(void) {
    uint16_t width = APP_WIDTH;
    return width;
}
C
grep -q '^#define APP_WIDTH 16$' app/app.c
