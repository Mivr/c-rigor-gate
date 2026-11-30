set -eu
# #332: a product header renames memcpy, and the binary includes it before <string.h>. The toolchain text of the unit
# then declares my_copy, never memcpy, so the names #325 reads from that text do not hold it.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary", "c_library")

c_library(name = "names", headers = ["names.h"], visibility = ["PUBLIC"])

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require", ":names"])
BUCK
cat > app/names.h <<'C'
#ifndef APP_NAMES_H
#define APP_NAMES_H

#define memcpy my_copy

#endif
C
cat > app/app.c <<'C'
#include "app/names.h"
#include <string.h>
#include "rt/platform.h"

int main(void) {
    return 0;
}
C
grep -q '^#define memcpy my_copy$' app/names.h
