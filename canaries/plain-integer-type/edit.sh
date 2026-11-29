set -eu
# T047 (PORT-01): a library struct member of plain `long` is 32 bits on ILP32 (wasm32) and 64 on LP64 (x86-64).
printf '\nstruct rec { long amount; };\n' >> util/util.c
grep -q 'struct rec { long amount; };' util/util.c
