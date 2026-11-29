set -eu
printf '\nstruct __attribute__((packed)) frame {\n    char tag;\n    int32_t value;\n};\nint32_t util_frame(int32_t v);\nint32_t util_frame(int32_t v) {\n    struct frame f = {1, v};\n    return f.value;\n}\n' >> util/util.c
