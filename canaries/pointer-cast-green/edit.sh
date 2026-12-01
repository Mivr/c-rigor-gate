set -eu
printf '\nstruct util_ctx { int32_t n; };\nstatic int util_ctx_cb(void *ctx) {\n    struct util_ctx *c = ctx;\n    return c->n;\n}\nint32_t util_ctx_get(int32_t n);\nint32_t util_ctx_get(int32_t n) {\n    struct util_ctx c = { n };\n    void *p = (void *)&c;\n    unsigned char *bytes = (unsigned char *)&c;\n    return util_ctx_cb(p) + bytes[0];\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,12 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t util_ctx_get(int32_t n);
+
+static void t_ctx(ctest_t *t)
+{
+    CHECK_EQ_I64(t, util_ctx_get(5), 10);
+    CHECK_EQ_I64(t, util_ctx_get(257), 258);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "ctx", t_ctx })
EOF
grep -q 't_ctx' util/util_test.c
