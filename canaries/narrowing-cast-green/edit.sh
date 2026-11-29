set -eu
printf '#ifndef UTIL_CONV_H\n#define UTIL_CONV_H\n#include <stddef.h>\n#include <stdint.h>\n\nenum conv_status { CONV_OK, CONV_RANGE };\nenum conv_status conv_size_to_u16(size_t value, uint16_t *out);\n\n#endif\n' > util/conv.h
printf '#include "conv.h"\n\nenum conv_status conv_size_to_u16(size_t value, uint16_t *out) {\n    if (value > UINT16_MAX) {\n        return CONV_RANGE;\n    }\n    *out = (uint16_t)value;\n    return CONV_OK;\n}\n' > util/conv.c
cat >> util/BUCK <<'EOT'

c_library(name = "conv", srcs = ["conv.c"], headers = ["conv.h"], visibility = ["PUBLIC"])
EOT
sed -i 's|    deps = \["//core:core"\],|    deps = ["//core:core", ":conv"],|' util/BUCK
grep -q ':conv' util/BUCK
sed -i 's|^#endif$|#include <stdint.h>\nuint16_t util_len16(size_t len);\n\n#endif|' util/util.h
printf '\n#include "conv.h"\nuint16_t util_len16(size_t len) {\n    uint16_t n = 0;\n    if (conv_size_to_u16(len, &n) != CONV_OK) {\n        return 0;\n    }\n    return n;\n}\n' >> util/util.c
sed -i 's|^CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })$|static void t_len16(ctest_t *t) {\n    CHECK_EQ_I64(t, util_len16(5U), 5);\n    CHECK_EQ_I64(t, util_len16(65535U), 65535);\n    CHECK_EQ_I64(t, util_len16(65536U), 0);\n}\n\nCTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "len16", t_len16 })|' util/util_test.c
grep -q t_len16 util/util_test.c
grep -q util_len16 util/util.h
