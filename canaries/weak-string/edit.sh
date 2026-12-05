set -eu
# R003 G3 (T035): the test only checks that the name function returns something (`!= NULL`), so the text can
# become empty or change by a byte unnoticed (`string-literal`).
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -11,3 +11,5 @@
     }
     return 0;
 }
+
+const char *core_label(void) { return "core"; }
--- a/core/core.h
+++ b/core/core.h
@@ -5,5 +5,6 @@

 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);
+const char *core_label(void);

 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,8 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static void t_label(ctest_t *t) {
+    CHECK(t, core_label() != 0);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "label", t_label })
EOF
