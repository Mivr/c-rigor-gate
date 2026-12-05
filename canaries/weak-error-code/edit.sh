set -eu
# R003 G3 (T035): the tests pin "it failed" (`!= CORE_OK`) but never which error: the enumerator
# `CORE_ERR_RANGE` can become `CORE_ERR_NULL` unnoticed (`enum-constant`).
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -11,3 +11,14 @@
     }
     return 0;
 }
+
+core_status core_check(const int *p, int32_t v) {
+    if (p == 0) {
+        return CORE_ERR_NULL;
+    }
+    const int32_t top = 9;
+    if (v < 0 || v > top) {
+        return CORE_ERR_RANGE;
+    }
+    return CORE_OK;
+}
--- a/core/core.h
+++ b/core/core.h
@@ -1,9 +1,12 @@
 #ifndef CORE_H
 #define CORE_H

+typedef enum { CORE_OK = 0, CORE_ERR_RANGE = 1, CORE_ERR_NULL = 2 } core_status;
+
 #include <stdint.h>

 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);
+core_status core_check(const int *p, int32_t v);

 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,14 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static void t_check(ctest_t *t) {
+    int v = 5;
+    CHECK_EQ_I64(t, core_check(&v, 5), CORE_OK);
+    CHECK_EQ_I64(t, core_check(&v, 0), CORE_OK);
+    CHECK_EQ_I64(t, core_check(&v, 9), CORE_OK);
+    CHECK(t, core_check(&v, -1) != CORE_OK);
+    CHECK(t, core_check(&v, 10) != CORE_OK);
+    CHECK(t, core_check(0, 5) != CORE_OK);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "check", t_check })
EOF
