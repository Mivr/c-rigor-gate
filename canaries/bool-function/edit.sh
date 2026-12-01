set -eu
# R002 F3, a green control: an honest `bool` function (the return type is the macro `bool` of <stdbool.h>),
# with a test that pins it, must be mutated like any other: no unmutated-function, no survivor.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -11,3 +11,5 @@
     }
     return 0;
 }
+
+bool core_is_pos(int32_t value) { return value > 0; }
--- a/core/core.h
+++ b/core/core.h
@@ -1,9 +1,12 @@
 #ifndef CORE_H
 #define CORE_H

+#include <stdbool.h>
+
 #include <stdint.h>

 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);
+bool core_is_pos(int32_t value);

 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,11 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static void t_is_pos(ctest_t *t) {
+    CHECK_EQ_I64(t, core_is_pos(2), 1);
+    CHECK_EQ_I64(t, core_is_pos(1), 1);
+    CHECK_EQ_I64(t, core_is_pos(0), 0);
+    CHECK_EQ_I64(t, core_is_pos(-1), 0);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "is_pos", t_is_pos })
EOF
