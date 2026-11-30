set -eu
# One byte through a pointer, no length: this canary is about plain char, not fuzzing (#34: an export that takes a byte
# buffer followed by an integer is a parser by its facts and must be fuzzed).
printf '\n#include <stdint.h>\nint32_t util_is_high(const uint8_t *s);\nint32_t util_is_high(const uint8_t *s) {\n    return s[0] >= 0x80;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'int32_t util_is_high(const uint8_t *s);\n\nstatic void t_high(ctest_t *t)\n{\n    const uint8_t high[2] = {0x80, 0x00};\n    const uint8_t low[2] = {0x7f, 0xff};\n    const uint8_t top[2] = {0xff, 0x00};\n    CHECK_EQ_I64(t, util_is_high(high), 1);\n    CHECK_EQ_I64(t, util_is_high(low), 0);\n    CHECK_EQ_I64(t, util_is_high(top), 1);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "high", t_high })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_high' util/util_test.c
