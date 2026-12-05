#!/bin/bash
# rename.sh NM ARCHIVE MAP HEADER: the private namespace `srv_` of the library ARCHIVE, for every symbol that it defines: MAP is for
# `llvm-objcopy --redefine-syms`, HEADER has a `#define NAME srv_NAME` each, for the code that uses the copy. NM is llvm-nm.
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C
nm=$1 archive=$2 map=$3 header=$4
symbols=$("$nm" --extern-only --defined-only --format=posix --print-file-name "$archive" | sed 's/^.*\]: \([^ ]*\) [A-Za-z] .*/\1/' | sort -u)
odd=$(sed '/^[A-Za-z_][A-Za-z0-9_]*$/d' <<< "$symbols")
[[ -z "$odd" && -n "$symbols" ]] || { echo "rename: $archive defines nothing, or an odd name: $odd" >&2; exit 1; }
awk '{ print $1, "srv_" $1 }' <<< "$symbols" > "$map"
{
  echo "/* generated: the private namespace of the self-test server library */"
  printf '#ifndef SRV_RENAME_H\n#define SRV_RENAME_H\n'
  awk '{ print "#define", $1, "srv_" $1 }' <<< "$symbols"
  echo "#endif"
} > "$header"
