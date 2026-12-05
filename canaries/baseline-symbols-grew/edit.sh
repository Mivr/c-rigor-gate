set -eu
# util_make_zeros: a second unit of //util:util that calls calloc, which util's policy does not allow.
printf '#include <stdlib.h>\n\n#include "util.h"\n\nint *util_make_zeros(size_t count);\nint *util_make_zeros(size_t count) { return calloc(count, sizeof(int)); }\n' > util/util_more.c
sed -i 's/srcs = \["util.c"\],/srcs = ["util.c", "util_more.c"],/' util/BUCK
grep -q 'util_more.c' util/BUCK
