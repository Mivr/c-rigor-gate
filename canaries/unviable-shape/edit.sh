set -eu
sed -i 's/^#endif/uint32_t core_sum_ff(void);\n\n#endif/' core/core.h
{ printf '\nuint32_t core_sum_ff(void) {\n    static const unsigned char table[32] = {'
  for i in $(seq 1 32); do if [ $(( (i - 1) % 8 )) = 0 ]; then printf '\n        '; fi; printf '255, '; done
  printf '};\n    const unsigned count = 32;\n    unsigned total = 0;\n    for (unsigned i = 0; i < count; i++) {\n        total += table[i];\n    }\n    return total;\n}\n'
} >> core/core.c
sed -i 's/^    CHECK_EQ_I64(t, core_add(-4, 4), 0);/&\n    CHECK_EQ_I64(t, core_sum_ff(), 8160);/' core/core_test.c
grep -q core_sum_ff core/core_test.c
