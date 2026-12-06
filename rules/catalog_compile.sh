#!/bin/sh
# catalog_compile.sh OUT ENDIAN COMPILER [FLAG...] -- CHECK...: the compile check of a catalog scan as a Buck2 action (docs/catalog.md).
# ENDIAN (rules/catalog_endian.c) is compiled as plain C, then each CHECK as preprocessed C (`-x cpp-output`). A CHECK that holds a
# directive other than a line marker or a pragma is refused, as the scanner refuses one: clang 19 honours a #define even in
# preprocessed C. A CHECK is a file or a directory, whose `.c` files are taken in name order: the check files
# `rigor-scan catalog_scan --confirm DIR` wrote. Every FLAG must be on the gate's list below: the mode's target and the flags that change
# a layout. Nothing of the unit's own command line reaches the compiler. The first compile that fails ends the run.
# OUT gets {"schema": 1, "compiled": BOOL, "message": TEXT or null}: the message is the first error of the compiler, from its last
# "catalog: " on when it holds one, or else the first line it wrote. Exit 0 with OUT written, red or green; 1 and no OUT for anything else.
set -u
export LC_ALL=C
refuse() {
  echo "catalog_compile.sh: $*" >&2
  exit 1
}
[ "$#" -ge 4 ] || refuse "usage: catalog_compile.sh OUT ENDIAN COMPILER [FLAG...] -- CHECK..."
out=$1 endian=$2 compiler=$3
shift 3
said=${BUCK_SCRATCH_PATH:?}/said
mkdir -p "$BUCK_SCRATCH_PATH" || refuse "cannot make its scratch directory"
[ -f "$endian" ] || refuse "no byte-order file $endian"
[ -f "$compiler" ] && [ -x "$compiler" ] || refuse "no compiler $compiler"
flags=""
while [ "$#" -gt 0 ] && [ "$1" != -- ]; do
  case $1 in
    --target=*[!A-Za-z0-9_.-]* | --target=) refuse "not a target: $1" ;;
    --target=* | -m32 | -m64 | -funsigned-char | -fsigned-char | -fshort-enums | -fno-short-enums | -fshort-wchar | -fno-short-wchar) ;;
    *) refuse "not a flag of the gate's list: $1" ;;
  esac
  flags="$flags $1"
  shift
done
[ "$#" -ge 2 ] || refuse "no check file after --"
shift
written() { # written COMPILED MESSAGE: OUT, the message as a JSON text or null
  if [ -z "$2" ]; then
    text=null
  else
    text=\"$(printf '%s' "$2" | tr -cd ' -~' | cut -c1-400 | sed 's/[\\"]/\\&/g')\"
  fi
  printf '{"schema": 1, "compiled": %s, "message": %s}\n' "$1" "$text" > "$out" || refuse "cannot write $out"
  exit 0
}
compile() { # compile LANGUAGE FILE: on to the next file, or OUT with the failure
  # shellcheck disable=SC2086 # each flag is one word of the list above
  "$compiler" $flags -x "$1" -std=c17 -w -fsyntax-only -fno-caret-diagnostics -fno-color-diagnostics -- "$2" > /dev/null 2> "$said"
  code=$?
  case $code in
    0) return 0 ;;
    1) ;;
    *) refuse "the compiler ended with $code on $2: $(head -c 400 "$said")" ;;
  esac
  line=$(grep -m 1 -F ": error: " "$said" || head -n 1 "$said")
  case $line in *"catalog: "*) line=catalog:${line##*catalog:} ;; esac
  written false "${line:-the compiler failed and said nothing}"
}
plain() { # plain FILE: refuse a directive other than a line marker or a pragma, as the scanner does
  found=$(awk '/^[ \t]*(#|%:)/ && !/^#[ \t]+[0-9]+([ \t]|$)/ && !/^#[ \t]*pragma([ \t]|$)/ { print FNR ": " $0; exit 1 }' "$1") ||
    refuse "a directive in a check file: $1:$(printf '%s' "$found" | head -c 200)"
}
compile c "$endian"
for check; do
  if [ -d "$check" ]; then
    for file in "$check"/*.c; do
      [ ! -e "$file" ] || [ -f "$file" ] || refuse "not a file: $file"
      [ ! -e "$file" ] || { plain "$file" && compile cpp-output "$file"; }
    done
  else
    [ -f "$check" ] || refuse "no check file $check"
    plain "$check"
    compile cpp-output "$check"
  fi
done
written true ""
