set -eu
printf '\nint util_strip_tag(int v);\nint util_Strip_tag(int v);\nint util_strip_tag(int v) {\n    return v + 1;\n}\nint util_Strip_tag(int v) {\n    return v + 2;\n}\n' >> util/util.c
