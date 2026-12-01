#!/bin/bash
# tree_manifest.sh TREE                  print the manifest of TREE: a line for each directory, link and executable, and the sha256 of each file
# tree_manifest.sh TREE MANIFEST [OUT]   exit 1 with the differences unless TREE is exactly MANIFEST; else write OUT
# Of the mode only the owner's execute bit counts: it is the one bit that a tree keeps on its way through the farm.
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C

manifest() { # manifest TREE: lines `VALUE  PATH`
  local odd tests=() text
  for text in '*[[:cntrl:]\\]*' '*  *' ' *' '* '; do tests+=(-name "$text" -o -lname "$text" -o); done # two spaces stand between VALUE and PATH
  odd=$(cd "$1" && find . "${tests[@]}" ! -type d ! -type f ! -type l)
  [ -z "$odd" ] || { echo "a name or a kind of file that cannot be in a manifest: $odd" >&2; return 1; }
  (cd "$1" && find . -mindepth 1 \( -type d -printf 'directory  %P\n' \) -o \( -type l -printf 'link to %l  %P\n' \) -o \( -type f -perm -u+x -printf 'executable  %P\n' \)) | sort
  (cd "$1" && find . -type f -print0 | sort -z | xargs -0 -r sha256sum) | sed 's|  \./|  |'
}

found=$(manifest "$1")
[ -n "$found" ] || { echo "there is nothing in $1" >&2; exit 1; }
[ "$#" -gt 1 ] || { printf '%s\n' "$found"; exit 0; }
if ! cmp -s "$2" - <<< "$found"; then
  echo "the tree is not the one of $2:" >&2
  awk '
    { at = index($0, "  "); path = substr($0, at + 2); value[FILENAME == ARGV[1], path] = value[FILENAME == ARGV[1], path] " " substr($0, 1, at - 1); paths[path] = 1 }
    END { for (path in paths) if (value[1, path] != value[0, path]) print (value[0, path] == "" ? "missing" : value[1, path] == "" ? "extra" : "changed") ": " path }
  ' "$2" - <<< "$found" | sort | sed -n 1,20p >&2
  exit 1
fi
[ "$#" -lt 3 ] || sha256sum < "$2" > "$3"
