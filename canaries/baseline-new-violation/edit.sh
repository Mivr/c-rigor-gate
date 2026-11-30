set -eu
# util_long: a 90-line function in the L2 module //util:util (function-length and statement-count, as structure-length).
{ printf '\nint32_t util_long(int32_t n);\nint32_t util_long(int32_t n) {\n    int total = 0;\n'
  for i in $(seq 1 90); do printf '    total += n + %d;\n' "$i"; done
  printf '    return total;\n}\n'; } >> util/util.c
# util_other: a second function of the same shape.
{ printf '\nint32_t util_other(int32_t n);\nint32_t util_other(int32_t n) {\n    int total = 0;\n'
  for i in $(seq 1 90); do printf '    total -= n + %d;\n' "$i"; done
  printf '    return total;\n}\n'; } >> util/util.c
