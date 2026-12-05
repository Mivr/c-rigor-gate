set -eu
perl -0pi -e 's/int32_t util_sum\(/struct adder {\n    int32_t (*add)(int32_t, int32_t);\n};\n\nstatic const struct adder adders[1] = {{core_add}};\n\nint32_t util_sum(/; s/        total = core_add\(total, values\[i\]\);/        total = adders[0].add(total, values[i]);/' util/util.c
grep -q 'adders\[0\].add' util/util.c
