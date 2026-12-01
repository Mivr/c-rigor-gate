set -eu
# core_hidden (unsigned (unsigned)) is cast through void * (-Wcast-function-type refuses a cast between
# function types) to the int (*)(int) that core_run_step calls
# through, and calls core_run_step: statically a cycle through a value between two different function types.
# (The cast pointer is never called, so the sanitizers that check function types stay quiet and the tests
# keep every mutant killed. The point is what the gate believes.)
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -11,3 +11,19 @@
     }
     return 0;
 }
+
+int32_t core_run_step(core_step_fn fn, int32_t value) {
+    return fn(value);
+}
+
+static int core_identity(int value) {
+    return value;
+}
+
+uint32_t core_hidden(uint32_t value) {
+    return (unsigned)core_run_step(core_identity, (int)value);
+}
+
+core_step_fn core_register(void) {
+    return (core_step_fn)(void *)core_hidden;
+}
--- a/core/core.h
+++ b/core/core.h
@@ -6,4 +6,10 @@
 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);

+typedef int (*core_step_fn)(int);
+
+int32_t core_run_step(core_step_fn fn, int32_t value);
+uint32_t core_hidden(uint32_t value);
+core_step_fn core_register(void);
+
 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,14 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static int t_inc(int value) {
+    return value + 1;
+}
+
+static void t_step(ctest_t *t) {
+    CHECK_EQ_I64(t, core_run_step(t_inc, 4), 5);
+    CHECK_EQ_I64(t, core_hidden(7u), 7);
+    CHECK_EQ_I64(t, core_register() != 0, 1);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "step", t_step })
EOF
