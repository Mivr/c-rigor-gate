set -eu
# R003 G2 (T035): a NULL-tolerant accessor whose test never passes a non-NULL pointer to anything but a zero.
# `core_get_or_zero` guards `*p` with `p != NULL`; the test only calls it with a pointer to 0, so skipping the read
# (the `condition` and `relational` mutants of a condition that contains the toolchain's `NULL`) goes unnoticed.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -1,5 +1,7 @@
 #include "core.h"

+#include <stddef.h>
+
 int32_t core_add(int32_t a, int32_t b) { return a + b; }

 int32_t core_sign(int32_t value) {
@@ -11,3 +13,11 @@
     }
     return 0;
 }
+
+int32_t core_get_or_zero(const int *p) {
+    int v = 0;
+    if (p != NULL) {
+        v = *p;
+    }
+    return v;
+}
--- a/core/core.h
+++ b/core/core.h
@@ -5,5 +5,6 @@

 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);
+int32_t core_get_or_zero(const int *p);

 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,9 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static void t_get(ctest_t *t) {
+    int zero = 0;
+    CHECK_EQ_I64(t, core_get_or_zero(&zero), 0);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "get", t_get })
EOF
