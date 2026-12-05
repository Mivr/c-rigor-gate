#!/bin/bash
# apk_pack.sh JAR BASE.apk LIB OUT.apk [CLASSES.dex]: the entries of BASE (what `aapt2 link` wrote) in their order, then classes.dex, then
# lib/arm64-v8a/LIB. Every entry is stored, because the object is mapped from the APK, and has one fixed time, so OUT depends on nothing
# else. JAR is the command line of the JDK's own `jar`.
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C
read -r -a jar <<< "$1"
base=$2 lib=$3 out=$4 dex=${5-}
work=$(mktemp -d)
trap 'rm -rf -- "${work:?}"' EXIT
zipinfo -1 "$base" > "$work/names"
odd=$(sed -n '/\/$/p;/^lib\//p;/^classes[0-9]*\.dex$/p' "$work/names")
[ -z "$odd" ] || { echo "apk_pack: the base APK must not hold $odd" >&2; exit 1; }
unzip -q -d "$work/tree" "$base" < /dev/null
[ -z "$dex" ] || { cat "$dex" > "$work/tree/classes.dex"; echo classes.dex >> "$work/names"; }
mkdir -p "$work/tree/lib/arm64-v8a"
cat "$lib" > "$work/tree/lib/arm64-v8a/${lib##*/}"
echo "lib/arm64-v8a/${lib##*/}" >> "$work/names"
entries=()
while IFS= read -r name; do entries+=(-C "$work/tree" "$name"); done < "$work/names"
"${jar[@]}" --create --file "$work/out.apk" --no-compress --no-manifest --date=1980-01-01T00:00:02Z "${entries[@]}" < /dev/null >&2
cat "$work/out.apk" > "$out"
