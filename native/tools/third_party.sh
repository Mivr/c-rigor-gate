#!/bin/bash
# native/tools/third_party.sh PACKAGE OUT_DIR: for the plain build (native/tools/cc_build.sh), the C and H files of the release that the BUCK
# file of the package in third_party/ pins, unpacked by third_party/unpack.sh into OUT_DIR/tree: exactly the list of the package's files.bzl.
# The archive is OUT_DIR/archive. It is copied from $RIGOR_ARCHIVES when that directory has a file of the archive's name, and downloaded
# from the pinned URL otherwise. Its size and sha256 must be the pinned ones. Prints the directory of the tree.
set -euo pipefail
export LC_ALL=C
root=$(cd "$(dirname "$0")/../.." && pwd)
package=$1 out=$2
build=$root/third_party/$package/BUCK

fail() { echo "native/tools/third_party.sh: $package: $1" >&2; exit 1; }

# pin KEY: the one value of `    KEY = VALUE,` in the package's BUCK, without quotes and brackets (a list is its words); the libraries of one
# package share their release.
pin() {
  local values
  values=$(sed -n "s/^    $1 = \(.*\),\$/\1/p" "$build" | tr -d '"[]' | tr ',' ' ' | sort -u)
  if [ -z "$values" ] || [ "$(wc -l <<< "$values")" != 1 ]; then
    fail "not one $1 in $build"
  fi
  echo "$values"
}

url=$(pin url)
sha256=$(pin sha256)
size=$(pin size_bytes)
top=$(pin top)
dirs=$(pin dirs)
mkdir -p "$out"
archive=$out/archive
if [ -n "${RIGOR_ARCHIVES:-}" ] && [ -f "$RIGOR_ARCHIVES/${url##*/}" ]; then
  cp -- "$RIGOR_ARCHIVES/${url##*/}" "$archive"
elif [ ! -f "$archive" ]; then
  curl -fsSL --retry 3 -o "$archive.part" "$url" || fail "could not download $url"
  mv -- "$archive.part" "$archive"
fi
[ "$(wc -c < "$archive")" = "$size" ] || fail "the archive is not $size bytes"
echo "$sha256  $archive" | sha256sum -c --quiet - || fail "the archive's sha256 is not $sha256"
grep -oE '"[^" ]+\.[ch]"' "$root/third_party/$package/files.bzl" | tr -d '"' | sort > "$out/files"
renames=()
while read -r source target; do
  renames+=(--rename "$source" "$target")
done < <(sed -n 's/^    renames = {\(.*\)},$/\1/p' "$build" | grep -oE '"[^"]+": "[^"]+"' | tr -d '":' | sort -u)
rm -rf -- "$out/tree"
# shellcheck disable=SC2086 # the directories have no blank
bash "$root/third_party/unpack.sh" "${renames[@]}" "$archive" "$top" "$out/tree" "$out/files" $dirs
echo "$out/tree"
