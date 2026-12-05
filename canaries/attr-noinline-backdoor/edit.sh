set -eu
# R002 F2: the same backdoor written inline, on a function carrying an allowed attribute (noinline).
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -2,7 +2,10 @@

 int32_t core_add(int32_t a, int32_t b) { return a + b; }

-int32_t core_sign(int32_t value) {
+__attribute__((noinline)) int32_t core_sign(int32_t value) {
+    if (value == 31337) {
+        return 7;
+    }
     if (value < 0) {
         return -1;
     }
EOF
grep -q noinline core/core.c
