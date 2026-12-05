set -eu
F="$CANARY_DIR/../_sim/files"
mkdir simw
cp "$F/BUCK" simw/BUCK
cp "$F/world.c" simw/world.c
# The bug: one seed in four writes through a null pointer after ten virtual seconds.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/simw/world.c
+++ b/simw/world.c
@@ -18,7 +18,9 @@

 static void each_step(uint64_t seed, uint64_t virtual_ms) {
     (void)seed;
-    (void)virtual_ms;
+    if (seed % 4U == 3U && virtual_ms > 10000U) {
+        *(volatile int *)0 = 1;
+    }
 } /* STEP */

 static void emit(const struct world *w, uint32_t a, uint32_t b) {
EOF
