set -eu
printf '\n#include <stdlib.h>\nint core_magnitude(int v);\nint core_magnitude(int v) { return abs(v); }\n' >> core/core.c
grep -q 'abs(v)' core/core.c
