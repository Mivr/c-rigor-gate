set -eu
perl -0pi -e 's/    int v = 0;\n/    int v = 7 - 7;\n/' util/util.c
grep -q 'int v = 7 - 7;' util/util.c
