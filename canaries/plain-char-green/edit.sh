set -eu
# One byte through a pointer, no length: this canary is about plain char, not fuzzing (#34: an export that takes a byte
# buffer followed by an integer is a parser by its facts and must be fuzzed).
printf '\n#include <stdint.h>\nint32_t util_is_high(const uint8_t *s);\nint32_t util_is_high(const uint8_t *s) {\n    const uint8_t high = 0x80;\n    return s[0] >= high;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,16 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t util_is_high(const uint8_t *s);
+
+static void t_high(ctest_t *t)
+{
+    const uint8_t high[2] = {0x80, 0x00};
+    const uint8_t low[2] = {0x7f, 0xff};
+    const uint8_t top[2] = {0xff, 0x00};
+    CHECK_EQ_I64(t, util_is_high(high), 1);
+    CHECK_EQ_I64(t, util_is_high(low), 0);
+    CHECK_EQ_I64(t, util_is_high(top), 1);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "high", t_high })
EOF
grep -q 't_high' util/util_test.c
