set -eu
# #325: a graded binary renames a function a toolchain header declares: every `memcpy` of the product is `my_copy`.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#include <string.h>
#include "rt/platform.h"

#define memcpy my_copy

int main(void) {
    return 0;
}
C
grep -q '^#define memcpy my_copy$' app/app.c
