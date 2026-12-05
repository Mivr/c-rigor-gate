set -eu
# R003 G4 (T050), S1s: `core_pair` returns a struct and is only called, never checked. Before T050 a struct
# return got no mutant at all (info `no-mutable-token`), so the module passed with the function untested.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -11,3 +11,11 @@
     }
     return 0;
 }
+
+struct core_pair core_pair(int32_t a, int32_t b)
+{
+    struct core_pair p;
+    p.lo = a;
+    p.hi = b;
+    return p;
+}
--- a/core/core.h
+++ b/core/core.h
@@ -5,5 +5,7 @@

 int32_t core_add(int32_t a, int32_t b);
 int32_t core_sign(int32_t value);
+struct core_pair { int32_t lo; int32_t hi; };
+struct core_pair core_pair(int32_t a, int32_t b);

 #endif
--- a/core/core_test.c
+++ b/core/core_test.c
@@ -14,4 +14,10 @@
     CHECK_EQ_I64(t, core_sign(9), 1);
 }

-CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })
+static void t_pair(ctest_t *t) {
+    struct core_pair p = core_pair(1, 2);
+    (void)p;
+    CHECK(t, 1);
+}
+
+CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "pair", t_pair })
EOF
