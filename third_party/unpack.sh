#!/bin/bash
# unpack.sh [--rename FROM TO]... ARCHIVE TOP OUT FILES DIR...: unpack the .c and .h files below the DIRs of a release whose top directory is
# TOP. They must be exactly the sorted list in FILES, so nothing can ride along unseen. With an empty FILES it prints the list that files.bzl
# needs. A --rename moves the release's file FROM (below a DIR, a template such as `config.h.generic`) to TO before that, and TO must not be in
# the release. Buck2 has checked the archive against its sha256. Nothing in the DIRs may be anything but a file or a directory.
set -euo pipefail
export LC_ALL=C
renames=()
while [ "${1-}" = --rename ]; do
  renames+=("$2" "$3")
  shift 3
done
archive=$1 top=$2 out=$3 files=$4
shift 4
mkdir -p "$out"
tar -xf "$archive" -C "$out" --no-same-owner --keep-old-files --strip-components=1 "${@/#/$top/}"
odd=$(find "$out" \( ! -type d ! -type f \) -o \( -type f -links +1 \) -o -name $'*\n*')
[ -z "$odd" ] || { echo "unpack: not a plain file: $odd" >&2; exit 1; }
for ((i = 0; i < ${#renames[@]}; i += 2)); do
  from=$out/${renames[i]} to=$out/${renames[i + 1]}
  [ -f "$from" ] && [ ! -e "$to" ] || { echo "unpack: cannot move ${renames[i]} to ${renames[i + 1]}" >&2; exit 1; }
  mv -- "$from" "$to"
done
find "$out" -type f ! -name '*.[ch]' -delete
find "$out" -mindepth 1 -type d -empty -delete
chmod -R a-x+X "$out"
(cd "$out" && find . -type f -printf '%P\n') | sort | diff "$files" - >&2 || { echo "unpack: the release and its list of files differ" >&2; exit 1; }
