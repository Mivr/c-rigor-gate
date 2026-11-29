set -eu
printf '\nint32_t kill(int32_t pid, int32_t sig);\nint (*const util_killer)(int, int) = kill;\n' >> util/util.c
grep -q util_killer util/util.c
