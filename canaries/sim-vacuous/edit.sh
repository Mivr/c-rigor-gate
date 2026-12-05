set -eu
F="$CANARY_DIR/../_sim/files"
mkdir simw
cp "$F/BUCK" simw/BUCK
cp "$F/world.c" simw/world.c
# The bug: the world ignores what the workload does to it (no intent, fault or restart reaches the trace or the state),
# so every seed of the club day looks the same and no invariant would ever see anything.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/simw/world.c
+++ b/simw/world.c
@@ -52,18 +52,19 @@
 }

 int world_apply(world_t *w, sim_intent_t intent) {
-    emit(w, (uint32_t)intent.kind, intent.arg);
-    w->sum += intent.arg + 1U;
+    (void)w;
+    (void)intent;
     return WORLD_OK;
 }

 int world_fault(world_t *w, sim_fault_t fault) {
-    emit(w, 100U + (uint32_t)fault.kind, fault.duration_ms);
+    (void)w;
+    (void)fault;
     return WORLD_OK;
 }

 int world_crash_restart(world_t *w) {
-    emit(w, 200, 0);
+    (void)w;
     return WORLD_OK;
 }

EOF
