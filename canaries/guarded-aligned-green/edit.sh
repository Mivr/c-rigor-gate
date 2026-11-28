set -eu
printf '\nstruct util_slot_t {\n    int value;\n} __attribute__((aligned(16)));\nint util_slot(int v);\nint util_slot(int v) {\n    struct util_slot_t s = {v};\n    return s.value;\n}\n' >> util/util.c
