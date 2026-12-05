set -eu
printf '\nint32_t count_tags(const int *p, int32_t n);\nint32_t count_tags(const int *p, int32_t n) {\n    int c = 0;\n    for (int i = 0; i < n; i++) {\n        if (p[i] > 0) {\n            c++;\n        }\n    }\n    return c;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,13 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t count_tags(const int *p, int32_t n);
+
+static void t_tags(ctest_t *t)
+{
+    const int values[5] = {1, 0, 3, 4, 7};
+    CHECK_EQ_I64(t, count_tags(values, 4), 3);
+    CHECK_EQ_I64(t, count_tags(values, 0), 0);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "tags", t_tags })
EOF
grep -q 't_tags' util/util_test.c
