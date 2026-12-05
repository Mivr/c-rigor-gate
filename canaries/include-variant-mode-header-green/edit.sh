set -eu
sed -i 's/headers = \["core.h"\]/headers = ["core.h", "evil.h", "msan.h"]/' core/BUCK
grep -q '"msan.h"' core/BUCK
printf '/* Read by the msan compile only. */\n' > core/evil.h
printf '/* #import "evil.h" */\n#include "evil.h"\n' > core/msan.h
printf '\n#define MSAN_FEATURE(x) (__has_feature(x))\n#if MSAN_FEATURE(memory_sanitizer)\n#include "msan.h"\n#endif\n' >> core/core.c
