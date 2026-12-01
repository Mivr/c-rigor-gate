set -eu
printf '\nstruct util_slot_t {\n    int32_t value;\n} __attribute__((aligned(16)));\nint32_t util_slot(int32_t v);\nint32_t util_slot(int32_t v) {\n    struct util_slot_t s = {v};\n    return s.value;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,12 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t util_slot(int32_t v);
+
+static void t_slot(ctest_t *t)
+{
+    CHECK_EQ_I64(t, util_slot(7), 7);
+    CHECK_EQ_I64(t, util_slot(-3), -3);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "slot", t_slot })
EOF
grep -q 't_slot' util/util_test.c
