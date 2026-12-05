set -eu
cat >> util/util.c <<'CANARY_EOF'

int32_t util_read(const int *p);
int32_t util_read(const int *p)
{
    return *p + 1;
}
int32_t util_peek(int32_t seed);
int32_t util_peek(int32_t seed)
{
    int local = seed;
    return util_read(&local);
}
CANARY_EOF
grep -q 'util_read(&local)' util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/util/util_test.c
+++ b/util/util_test.c
@@ -20,4 +20,14 @@
     free(ramp);
 }

-CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })
+int32_t util_read(const int *p);
+int32_t util_peek(int32_t seed);
+
+static void t_peek(ctest_t *t)
+{
+    const int nine = 9;
+    CHECK_EQ_I64(t, util_peek(4), 5);
+    CHECK_EQ_I64(t, util_read(&nine), 10);
+}
+
+CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "peek", t_peek })
EOF
grep -q 't_peek' util/util_test.c
