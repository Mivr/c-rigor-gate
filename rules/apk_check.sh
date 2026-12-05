#!/bin/bash
# apk_check.sh --lib libNAME.so --declared BASE.apk --cert FILE --entries LIST --classes LIST --exports LIST --elf-check SCRIPT
#              --readelf CMD --nm CMD --dexdump CMD --zipalign CMD --apksigner CMD --aapt2 CMD APK [OUT]
# Accept the signed APK of a `c_apk`, and write OUT, only when it is exactly what was declared. Otherwise print every problem as
# `  [check] text` and exit 1. BASE.apk holds the declared manifest, CERT the SHA-256 of the one certificate that may sign. Each LIST is
# sorted and has one name a line: the entries of the APK, the classes of its dex, the symbols of its object.
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C
declare -A given
while [[ "${1-}" = --* ]]; do given[${1#--}]=$2; shift 2; done
cert=$(cat "${given[cert]}")
classes=$(cat "${given[classes]}")
apk=$1 out=${2-} lib=${given[lib]} entry=lib/arm64-v8a/${given[lib]}
read -r -a dexdump <<< "${given[dexdump]}"
read -r -a zipalign <<< "${given[zipalign]}"
read -r -a apksigner <<< "${given[apksigner]}"
read -r -a aapt2 <<< "${given[aapt2]}"
work=$(mktemp -d)
trap 'rm -rf -- "${work:?}"' EXIT
: > "$work/problems"
problem() { echo "  [$1] $(tr '\n' ' ' <<< "$2" | cut -c1-1000)" >> "$work/problems"; }
number() { od -An -tu4 -j"$1" -N4 "$work/classes.dex" | tr -d ' '; } # number OFFSET: the one at this place of the dex
compare() { # compare CHECK WORD EXPECTED FOUND: each line that is in only one of the sorted lists, and each that FOUND repeats
  uniq "$4" > "$work/once"
  {
    uniq -d "$4" | sed "s|^|  [$1] repeated $2 |"
    comm -13 "$3" "$work/once" | sed "s|^|  [$1] unexpected $2 |"
    comm -23 "$3" "$work/once" | sed "s|^|  [$1] missing $2 |"
  } >> "$work/problems"
}

zipinfo -1 "$apk" > "$work/unsorted" 2>&1 || { echo "apk_check: $apk is not a readable zip archive: $(head -n 1 "$work/unsorted")" >&2; exit 1; }
sort "$work/unsorted" > "$work/names"
compare entries entry "${given[entries]}" "$work/names"
odd=$(zipinfo -s "$apk" '*' | awk '$6 != "stor"')
[ -z "$odd" ] || problem entries "every entry must be stored, not compressed: $odd"
unzip -tqq "$apk" > "$work/log" 2>&1 < /dev/null || problem entries "unzip cannot read every entry: $(head -n 1 "$work/log")"

if unzip -p "$apk" "$entry" > "$work/$lib" 2> "$work/log" < /dev/null; then
  mapfile -t symbols < "${given[exports]}"
  said=$(bash "${given[elf-check]}" "${given[readelf]}" "${given[nm]}" 16384 "$work/$lib" "$work/accepted" "${symbols[@]}" 2>&1) || problem library "$said"
else
  problem library "$lib cannot be unpacked: $(head -n 1 "$work/log")"
fi

if [ -z "$classes" ]; then
  : # no Java was declared, so an APK with a classes.dex has an unexpected entry
elif ! unzip -p "$apk" classes.dex > "$work/classes.dex" 2> "$work/log" < /dev/null; then
  problem dex "classes.dex cannot be unpacked: $(head -n 1 "$work/log")"
elif ! "${dexdump[@]}" "$work/classes.dex" > "$work/dex" 2> "$work/log" < /dev/null; then
  problem dex "dexdump refused classes.dex: $(tail -n 1 "$work/log")"
else
  sed -n "s|^  Class descriptor  : 'L\(.*\);'\$|\1|p" "$work/dex" | tr / . | sort > "$work/classes"
  compare dex class "${given[classes]}" "$work/classes"
  # dexdump says nothing about bytes after the file, and prints some texts of the dex, which may look like a class, as they are
  size=$(stat -c %s "$work/classes.dex")
  count=$(wc -l < "$work/classes")
  said="$(number 32) bytes and $(number 96) classes"
  [ "$said" = "$size bytes and $count classes" ] || problem dex "classes.dex has $size bytes and $count classes, its header says $said"
fi

if "${zipalign[@]}" -c -P 16 -v 4 "$apk" > "$work/log" 2>&1 < /dev/null; then
  # zipalign reads the archive like Android, zipinfo may know an entry by a second name
  sed -n 's/^ *[0-9]* \(.*\) (OK.*)$/\1/p' "$work/log" | sort | cmp -s - "$work/names" || problem zipalign "it finds other entries than zipinfo: $(cat "$work/log")"
else
  problem zipalign "zipalign refused it: $(sed '/(OK/d' "$work/log" | tail -n 2)"
fi

if "${apksigner[@]}" verify --verbose --print-certs --min-sdk-version 28 "$apk" > "$work/log" 2>&1 < /dev/null; then
  grep -qx 'Number of signers: 1' "$work/log" || problem signature "there must be exactly one signer"
  grep -q '^Verified using v[23] scheme.*: true$' "$work/log" || problem signature "neither the v2 nor the v3 scheme holds"
  found=$(sed -n 's/^Signer #.*certificate SHA-256 digest: //p' "$work/log")
  [ "$found" = "$cert" ] || problem signature "signer certificate SHA-256 is [$found], not the pinned one"
else
  problem signature "apksigner verify refused it: $(sed '/^WARNING/d' "$work/log" | head -n 2)"
fi

# with what aapt2 says on stderr: it warns about a resource that is missing in the APK, and exits 0
"${aapt2[@]}" dump xmltree --file AndroidManifest.xml "${given[declared]}" > "$work/xml.declared" 2>&1 < /dev/null
grep -q '^ *E: manifest' "$work/xml.declared" || { echo "apk_check: aapt2 does not show the declared manifest" >&2; exit 1; }
if ! "${aapt2[@]}" dump xmltree --file AndroidManifest.xml "$apk" > "$work/xml.found" 2>&1 < /dev/null; then
  problem manifest "aapt2 cannot read it: $(head -n 2 "$work/xml.found")"
elif ! cmp -s "$work/xml.declared" "$work/xml.found"; then
  problem manifest "the manifest differs from the declaration: $(comm -3 <(sort "$work/xml.declared") <(sort "$work/xml.found") | head -n 2)"
fi

if [ -s "$work/problems" ]; then
  { echo "apk_check: $apk is not acceptable:"; cat "$work/problems"; } >&2
  exit 1
fi
said="apk_check: entries, dex, library (16 KB), zipalign, signature and manifest all hold"
echo "$said"
[ -z "$out" ] || echo "$said" > "$out"
