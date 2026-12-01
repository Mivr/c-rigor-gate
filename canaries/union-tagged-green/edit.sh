set -eu
printf '\n#include <stdint.h>\nenum util_kind { UTIL_FLOAT, UTIL_UINT };\nstruct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };\nint32_t util_msg_get(const struct util_msg *m);\nint32_t util_msg_get(const struct util_msg *m) {\n    if (m->k == UTIL_UINT) {\n        return (int)m->v.u;\n    }\n    return 0;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,16 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+enum util_kind { UTIL_FLOAT, UTIL_UINT };
+struct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };
+int32_t util_msg_get(const struct util_msg *m);
+
+static void t_msg(ctest_t *t)
+{
+    const struct util_msg uint_msg = {UTIL_UINT, {.u = 7U}};
+    const struct util_msg float_msg = {UTIL_FLOAT, {.f = 1.5f}};
+    CHECK_EQ_I64(t, util_msg_get(&uint_msg), 7);
+    CHECK_EQ_I64(t, util_msg_get(&float_msg), 0);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "msg", t_msg })
EOF
grep -q 't_msg' util/util_test.c
