set -eu
# #31: a module that was L1 before the levels were removed (no limits, no exports check, not mutated). It keeps its
# old shape: a 120-line function (`{` to `}`) that its exports list does not name, and no test of its own package.
mkdir -p old
cat > old/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library")

c_library(name = "old", srcs = ["old.c"], headers = ["old.h"], visibility = ["PUBLIC"])
EOT
printf '#ifndef OLD_H\n#define OLD_H\n\n#include <stdint.h>\n\nint32_t old_twice(int32_t a);\nint32_t old_long(int32_t n);\n\n#endif\n' > old/old.h
{ printf '#include "old.h"\n\nint32_t old_twice(int32_t a) {\n    return a + a;\n}\n\nint32_t old_long(int32_t n) {\n    int32_t total = 0;\n'
  for i in $(seq 1 116); do printf '    total += n + %d;\n' "$i"; done
  printf '    return total;\n}\n'; } > old/old.c
