set -eu
F="$CANARY_DIR/../_fuzz/files"
mkdir parse
cp "$F/parse.h" parse/parse.h
cp "$F/parse_test.c" parse/parse_test.c
cp "$F/fixed.c" parse/parse.c
cp "$F/fz_call.c" parse/fz_fuzz.c
cp "$F/BUCK.corpus" parse/BUCK
mkdir parse/corpus
cp "$F/corpus/seed" parse/corpus/seed
cp "$F/corpus/regress-oob" parse/corpus/regress-oob
