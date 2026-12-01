set -eu
F="$CANARY_DIR/../_oracle/files"
mkdir oraclew
cp "$F/BUCK" oraclew/BUCK
cp "$F/replay.c" oraclew/replay.c
# The bug: `cancel` clears the digits only when more than one was entered.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/oraclew/replay.c
+++ b/oraclew/replay.c
@@ -70,7 +70,7 @@
     } else if (has_op(line, "backspace") && pad->entered > 0) {
         pad->entered--;
     } else if (has_op(line, "cancel")) {
-        pad->entered = 0;
+        pad->entered = pad->entered > 1 ? 0 : pad->entered;
     }
 }

EOF
