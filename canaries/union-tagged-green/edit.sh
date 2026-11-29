set -eu
printf '\n#include <stdint.h>\nenum util_kind { UTIL_FLOAT, UTIL_UINT };\nstruct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };\nint32_t util_msg_get(const struct util_msg *m);\nint32_t util_msg_get(const struct util_msg *m) {\n    if (m->k == UTIL_UINT) {\n        return (int)m->v.u;\n    }\n    return 0;\n}\n' >> util/util.c
