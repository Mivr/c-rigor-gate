set -eu
F="$CANARY_DIR/../_sim/files"
mkdir simw
cp "$F/BUCK" simw/BUCK
cp "$F/world.c" simw/world.c
# The bug: a counter that survives world_init (state outside the world) leaks into the trace stamp, so the second run of a seed differs.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/simw/world.c
+++ b/simw/world.c
@@ -12,8 +12,11 @@

 static struct world g_world;

+static uint64_t g_leak;
+
 static uint64_t stamp(uint64_t virtual_ms) {
-    return virtual_ms;
+    const uint64_t leak_step = 7U;
+    return virtual_ms + (g_leak++ / leak_step);
 } /* STAMP */

 static void each_step(uint64_t seed, uint64_t virtual_ms) {
EOF
