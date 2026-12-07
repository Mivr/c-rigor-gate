#!/bin/bash
# native/link.sh OUT ARCHIVES PLAN AR ARGS LINKER...: one action for a program (#460). Each line of PLAN, `NAME OBJECT...`, becomes
# the archive ARCHIVES/NAME (`AR qcsD`, objects in their order), and then `LINKER -o OUT @ARGS ARCHIVE...` links them in the
# order of PLAN. The last line of PLAN has no newline. Any failure fails the action.
set -euo pipefail
out=$1 archives=$2 plan=$3 ar=$4 args=$5
shift 5
mkdir -p -- "$archives"
linked=()
while IFS= read -r text || [ -n "$text" ]; do
  read -r -a line <<< "$text"
  "$ar" qcsD "$archives/${line[0]}" "${line[@]:1}"
  linked+=("$archives/${line[0]}")
done < "$plan"
[ "${#linked[@]}" = "$(grep -c '' "$plan")" ] || { echo "native/link.sh: $plan has ${#linked[@]} archives read of $(grep -c '' "$plan") lines" >&2; exit 1; }
"$@" -o "$out" "@$args" "${linked[@]}"
