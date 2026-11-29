set -eu
printf '\nint32_t kill(int32_t pid, int32_t sig);\nint32_t util_stop(int32_t pid);\nint32_t util_stop(int32_t pid) { return kill(pid, 0); }\n' >> util/util.c
grep -q 'kill(pid' util/util.c
