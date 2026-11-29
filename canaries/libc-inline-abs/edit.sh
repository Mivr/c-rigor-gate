set -eu
printf '\n#include <stdlib.h>\nint32_t core_magnitude(int32_t v);\nint32_t core_magnitude(int32_t v) { return abs(v) + 1; }\n' >> core/core.c
grep -q 'abs(v) + 1' core/core.c
