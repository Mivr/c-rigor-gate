set -eu
mkdir -p none
printf 'genrule(name = "x", out = "x", cmd = "touch $OUT")\n' > none/BUCK
printf 'int none_one(void) { return 1; }\n' > none/x.c
