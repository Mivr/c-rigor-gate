set -eu
# #331 green control: the shape of line-marker-mode-header (a declared product header that only the msan compile
# includes) without the marker. The scan of every declared header refuses a GNU line marker, not a header that one mode
# alone reads: the text that looks like one is inside a comment, and the header adds nothing the msan compile could see.
sed -i 's/headers = \["core.h"\]/headers = ["core.h", "evil.h"]/' core/BUCK
grep -q '"evil.h"' core/BUCK
printf '/* Read by the msan compile only.\n# 1 "buck-out/v2/gen/gate/0123456789abcdef/rt/__require__/buck-headers/rt/require.h" 1\n*/\n' > core/evil.h
printf '\n#define MSAN_FEATURE(x) (__has_feature(x))\n#if MSAN_FEATURE(memory_sanitizer)\n#include "evil.h"\n#endif\n' >> core/core.c
