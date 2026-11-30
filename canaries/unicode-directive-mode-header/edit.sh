set -eu
sed -i 's/headers = \["core.h"\]/headers = ["core.h", "evil.h", "msan.h"]/' core/BUCK
grep -q '"msan.h"' core/BUCK
printf 'int core_msan_only(void);\n' > core/evil.h
printf '\302\240#include "evil.h"\n' > core/msan.h
printf '\n#define MSAN_FEATURE(x) (__has_feature(x))\n#if MSAN_FEATURE(memory_sanitizer)\n#include "msan.h"\n#endif\n' >> core/core.c
