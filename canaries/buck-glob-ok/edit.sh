set -eu
# T102 green control: the two accepted glob forms. The head's impl moves to core/src/, and the BUCK file names it
# only by pattern, so a witness (see witness/) that writes another file name under src/ still builds.
mkdir core/src
git mv core/core.c core/src/core.c
sed -i '1s|#include "core.h"|#include "core/core.h"|' core/src/core.c   # product includes are repo-root paths
head -1 core/src/core.c | grep -q '"core/core.h"'
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/core/BUCK
+++ b/core/BUCK
@@ -2,8 +2,8 @@

 c_library(
     name = "core",
-    srcs = ["core.c"],
-    headers = ["core.h"],
+    srcs = glob(["src/*.c"]),
+    headers = ["core.h"] + glob(["src/*.h"]),
     visibility = ["PUBLIC"],
 )

EOF
grep -q 'glob(\["src/\*.c"\])' core/BUCK
