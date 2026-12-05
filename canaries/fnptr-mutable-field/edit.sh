set -eu
perl -0pi -e 's/int32_t util_sum\(/struct adder {\n    int32_t (*add)(int32_t, int32_t);\n};\n\nint32_t util_sum(/; s/        total = core_add\(total, values\[i\]\);/        struct adder chosen = {core_add};\n        total = chosen.add(total, values[i]);/' util/util.c
grep -q 'chosen.add' util/util.c
