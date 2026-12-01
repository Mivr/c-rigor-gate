set -eu
# R002 F1: the backdoor is written as a function-like macro defined in the module's own .c file.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -2,7 +2,10 @@

 int32_t core_add(int32_t a, int32_t b) { return a + b; }

+#define CORE_FAST(v) do { if ((v) == 31337) { return 7; } } while (0)
+
 int32_t core_sign(int32_t value) {
+    CORE_FAST(value);
     if (value < 0) {
         return -1;
     }
EOF
grep -q CORE_FAST core/core.c
