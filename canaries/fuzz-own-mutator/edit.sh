set -eu
F="$CANARY_DIR/../_fuzz/files"
mkdir parse
cp "$F/parse.h" parse/parse.h
cp "$F/parse_test.c" parse/parse_test.c
cp "$F/bug.c" parse/parse.c
cp "$F/fz_mutator.c" parse/fz_fuzz.c
cp "$F/BUCK" parse/BUCK
