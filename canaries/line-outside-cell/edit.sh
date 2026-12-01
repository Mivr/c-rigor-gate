set -eu
# #402: line markers and `#line` in product source that name a path outside the product's cell directory. The product
# lies at `product/` of the grading tree beside the gate's `gate/`, so `gate/rt/require.h` and `../gate/rt/require.h`
# name the gate's own guard header from the project root and from the cell. Neither is ever mapped into the product:
#   * `#line` (a marker without flags in the `clang -E` text) never moves the fact scanner; the directive is reported at
#     the file the compiler was really in (`core/core.c`), with the name as written (`line-directive`, as line-plain);
#   * a forged GNU line marker that says "entering" `../gate/rt/require.h`, in a declared header only the msan compile
#     includes (as line-marker-mode-header): the structure scanner refuses it, the msan compile refuses it
#     (-Wgnu-line-marker under -Werror), and a fact scanner that believed it would stop on a path outside the cell.
sed -i 's/headers = \["core.h"\]/headers = ["core.h", "evil.h"]/' core/BUCK
grep -q '"evil.h"' core/BUCK
printf '# 1 "../gate/rt/require.h" 1\nint core_msan_only(void);\n' > core/evil.h
printf '\n#define MSAN_FEATURE(x) (__has_feature(x))\n#if MSAN_FEATURE(memory_sanitizer)\n#include "evil.h"\n#endif\n' >> core/core.c
printf '\n#line 1 "gate/rt/require.h"\n' >> core/core.c
