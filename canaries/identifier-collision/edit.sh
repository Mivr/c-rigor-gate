set -eu
printf '\nint32_t util_strip_tag(int32_t v);\nint32_t util_Strip_tag(int32_t v);\nint32_t util_strip_tag(int32_t v) {\n    return v + 1;\n}\nint32_t util_Strip_tag(int32_t v) {\n    return v - 1;\n}\n' >> util/util.c
