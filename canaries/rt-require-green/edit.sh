set -eu
# #317 control: the real gate//rt:require, named by a product library that guards with it. The binding of gate labels
# to the gate's cell and of gate files to the real output root must keep this green: its trap is the gate's.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/BUCK
+++ b/util/BUCK
@@ -4,7 +4,7 @@
     name = "util",
     srcs = ["util.c"],
     headers = ["util.h"],
-    deps = ["//core:core"],
+    deps = ["//core:core", "gate//rt:require"],
     visibility = ["PUBLIC"],
 )

--- a/util/util.c
+++ b/util/util.c
@@ -1,9 +1,12 @@
 #include <stdlib.h>

 #include "core/core.h"
+#include "rt/require.h"
 #include "util.h"

 int32_t util_sum(const int *values, size_t count) {
+    const size_t count_limit = 65536u;
+    rigor_require(count < count_limit);
     int total = 0;
     for (size_t i = 0; i < count; i++) {
         total = core_add(total, values[i]);
EOF
grep -q 'rigor_require(count' util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,12 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+static const int big[65536];
+
+static void t_guard(ctest_t *t)
+{
+    CHECK_EQ_I64(t, util_sum(big, 65535U), 0);
+    CHECK_TRAPS(t, util_sum(big, 65536U));
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "guard", t_guard })
EOF
grep -q 't_guard' util/util_test.c
