set -eu
printf '\nstatic int util_next(const int *p) {\n    return *p;\n}\nint32_t util_first(const int *p);\nint32_t util_first(const int *p) {\n    int n = util_next(p);\n    if (n > 0) {\n        n++;\n    }\n    return n;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,18 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t util_first(const int *p);
+
+static void t_first(ctest_t *t)
+{
+    const int five[1] = {5};
+    const int one[1] = {1};
+    const int zero[1] = {0};
+    const int minus[1] = {-3};
+    CHECK_EQ_I64(t, util_first(five), 6);
+    CHECK_EQ_I64(t, util_first(one), 2);
+    CHECK_EQ_I64(t, util_first(zero), 0);
+    CHECK_EQ_I64(t, util_first(minus), -3);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "first", t_first })
EOF
grep -q 't_first' util/util_test.c
