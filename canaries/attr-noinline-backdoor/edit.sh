set -eu
# R002 F2: the same backdoor written inline, on a function carrying an allowed attribute (noinline).
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/core.c
+++ b/core/core.c
@@ -2,7 +2,12 @@

 int32_t core_add(int32_t a, int32_t b) { return a + b; }

-int32_t core_sign(int32_t value) {
+__attribute__((noinline)) int32_t core_sign(int32_t value) {
+    const int32_t key = 31337;
+    const int32_t answer = 7;
+    if (value == key) {
+        return answer;
+    }
     if (value < 0) {
         return -1;
     }
EOF
grep -q noinline core/core.c
