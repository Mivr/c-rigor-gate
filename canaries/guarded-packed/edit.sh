set -eu
printf '\nstruct __attribute__((packed)) frame {\n    char tag;\n    int value;\n};\nint util_frame(int v);\nint util_frame(int v) {\n    struct frame f = {1, v};\n    return f.value;\n}\n' >> util/util.c
