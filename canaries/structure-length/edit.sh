set -eu
{ printf '\nint32_t util_long(int32_t n);\nint32_t util_long(int32_t n) {\n    int total = 0;\n'
  for i in $(seq 1 90); do printf '    total += n + %d;\n' "$i"; done
  printf '    return total;\n}\n'; } >> util/util.c
