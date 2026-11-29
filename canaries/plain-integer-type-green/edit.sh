set -eu
# T047 green control: the same member spelled with a fixed-width type (util.h includes <stdint.h>).
printf '\nstruct rec { int64_t amount; };\n' >> util/util.c
grep -q 'struct rec { int64_t amount; };' util/util.c
