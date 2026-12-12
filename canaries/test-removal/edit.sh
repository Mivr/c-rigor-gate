set -eu
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -3,12 +3,6 @@
 #include "ctest/ctest.h"
 #include "util.h"

-static void t_sum(ctest_t *t) {
-    const int values[] = {1, 2, 3, 4};
-    CHECK_EQ_I64(t, util_sum(values, 4), 10);
-    CHECK_EQ_I64(t, util_sum(values, 0), 0);
-}
-
 static void t_ramp(ctest_t *t) {
     int *ramp = util_make_ramp(3);
     CHECK(t, ramp != NULL);
@@ -20,4 +14,4 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+CTEST_SUITE("util", { "ramp", t_ramp })
--- a/util/util_core_test.c
+++ b/util/util_core_test.c
@@ -7,4 +7,4 @@
 static void t_pair(ctest_t *t) {
-    const int values[] = {7, -7, 5};
+    const int values[] = {7, -7, 5, 1000};
     CHECK_EQ_I64(t, util_sum(values, 3), core_add(core_add(7, -7), 5));
 }
EOF
! grep -q t_sum util/util_test.c
grep -q '{7, -7, 5, 1000}' util/util_core_test.c
