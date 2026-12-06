set -eu
F="$CANARY_DIR/../_fuzz/files"
mkdir parse
cp "$F/parse.h" parse/parse.h
cp "$F/parse_test.c" parse/parse_test.c
cp "$F/fixed.c" parse/parse.c
cp "$F/done.h" parse/done.h
cp "$F/done.c" parse/done.c
cp "$F/fz_done.c" parse/fz_fuzz.c
cp "$F/BUCK.done" parse/BUCK
