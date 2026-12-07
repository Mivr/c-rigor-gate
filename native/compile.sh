#!/bin/bash
# native/compile.sh OUT ARGS COUNT SOURCE... COMPILER...: one action for a chunk of a directory's sources (#460). Each SOURCE
# becomes OUT/<its name>.o with `COMPILER -o OBJECT @ARGS -c SOURCE`, the command a per-file action ran. Any failure fails the
# action, so no partial set of objects is ever an output.
set -euo pipefail
out=$1 args=$2 count=$3
shift 3
sources=("${@:1:count}")
shift "$count"
mkdir -p -- "$out"
for source in "${sources[@]}"; do
  "$@" -o "$out/${source##*/}.o" "@$args" -c "$source"
done
