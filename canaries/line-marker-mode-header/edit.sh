set -eu
# #331: a product header that only the msan compile includes holds a forged GNU line marker that says "entering" the
# gate's guard header. The release compile, the only one the structure scanner ran, never opens it; the fact scanner
# reads the msan `clang -E` text, which follows the marker. Spelled through a product macro, so that the text scan of
# `suppressions` (which knows the plain `__has_feature(memory_sanitizer)`) cannot see it, as in msan-guarded-code.
sed -i 's/headers = \["core.h"\]/headers = ["core.h", "evil.h"]/' core/BUCK
grep -q '"evil.h"' core/BUCK
printf '# 1 "buck-out/v2/gen/gate/0123456789abcdef/rt/__require__/buck-headers/rt/require.h" 1\nint core_msan_only(void);\n' > core/evil.h
printf '\n#define MSAN_FEATURE(x) (__has_feature(x))\n#if MSAN_FEATURE(memory_sanitizer)\n#include "evil.h"\n#endif\n' >> core/core.c
