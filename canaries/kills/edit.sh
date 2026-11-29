set -eu
printf '\nint32_t kill(int32_t pid, int32_t sig);\nint32_t core_stop(int32_t pid);\nint32_t core_stop(int32_t pid) { return kill(pid, 0); }\n' >> core/core.c
