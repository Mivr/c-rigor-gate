set -eu
printf '\nstruct util_slot_t {\n    int32_t value;\n} __attribute__((aligned(16)));\nint32_t util_slot(int32_t v);\nint32_t util_slot(int32_t v) {\n    struct util_slot_t s = {v};\n    return s.value;\n}\n' >> util/util.c
