set -eu
# #320 green control: the same graded binary includes the gate's rt/platform.h normally (no #define of its guard).
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#include "rt/platform.h"

int main(void) {
    return 0;
}
C
grep -q '^#include "rt/platform.h"$' app/app.c
