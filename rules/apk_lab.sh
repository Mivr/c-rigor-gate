#!/bin/bash
# apk_lab.sh --apk APK --lib libNAME.so --manifest XML --classes LIST --wide libWIDE.so --readback LIST --keystore KS --link CMD --jar CMD
#            --keytool CMD --aapt2 CMD --apksigner CMD --zipalign CMD OUT CHECK...
# Test tooling of selftest/android.sh. It reads the real APK back, then breaks it in one way after the other and demands that CHECK (the
# command line of apk_check.sh with the real declaration) refuses each for the reason it should. OUT is written only when every step holds.
# All of it is one action on a worker, because the farm does not serve the build-tools files to a client (docs/toolchain.md).
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C
declare -A given
while [[ "${1-}" = --* ]]; do given[${1#--}]=$2; shift 2; done
out=$1
shift
check=("$@")
read -r -a link <<< "${given[link]}"
read -r -a jar <<< "${given[jar]}"
read -r -a keytool <<< "${given[keytool]}"
read -r -a aapt2 <<< "${given[aapt2]}"
read -r -a apksigner <<< "${given[apksigner]}"
read -r -a zipalign <<< "${given[zipalign]}"
apk=${given[apk]} lib=lib/arm64-v8a/${given[lib]}
work=$(mktemp -d)
trap 'rm -rf -- "${work:?}"' EXIT
fail() { echo "FAIL: $1" >&2; [ -z "${2-}" ] || cat "$2" >&2; exit 1; }
say() { echo "  $1" | tee -a "$work/log"; }
quiet() { "$@" > "$work/said" 2>&1 < /dev/null || fail "$*" "$work/said"; }

sign() { # sign IN OUT [KEYSTORE ALIAS]
  quiet "${apksigner[@]}" sign --ks "${3-${given[keystore]}}" --ks-pass pass:android --ks-key-alias "${4-androiddebugkey}" --key-pass pass:android \
    --min-sdk-version 28 --alignment-preserved true --v1-signing-enabled false --v4-signing-enabled false --out "$2" "$1"
}
pack() { # pack DIR OUT [OPTION]: the files below DIR, stored (OPTION: what `jar` gets in place of --no-compress), not aligned
  local names entries=() name
  names=$(cd "$1" && find . -type f -printf '%P\n' | sort)
  while IFS= read -r name; do entries+=(-C "$1" "$name"); done <<< "$names"
  quiet "${jar[@]}" --create --file "$2" "${3---no-compress}" --no-manifest --date=1980-01-01T00:00:02Z "${entries[@]}"
}
repack() { # repack NAME [OPTION]: the APK of the tree $work/NAME, aligned and signed with the debug key
  pack "$work/$1" "$work/$1.raw" "${@:2}"
  quiet "${zipalign[@]}" -f -P 16 4 "$work/$1.raw" "$work/$1.aligned"
  sign "$work/$1.aligned" "$work/$1.apk"
}
tree() { mkdir "$work/$1"; unzip -q -d "$work/$1" "$apk" < /dev/null; }
refused() { # refused NAME APK CHECKS TEXT [OPTION VALUE]...: the problems are of exactly these CHECKS, and TEXT is one of them
  local name=$1 file=$2 kinds=$3 text=$4 code=0 found
  shift 4
  "${check[@]}" "$@" "$file" > "$work/refusal" 2>&1 || code=$?
  [ "$code" = 1 ] || fail "$name: the check exited $code, expected 1" "$work/refusal"
  found=$(sed -n 's/^  \[\([a-z]*\)\] .*/\1/p' "$work/refusal" | sort -u | paste -s -d ' ')
  [ "$found" = "$kinds" ] || fail "$name: refused by [$found], expected [$kinds]" "$work/refusal"
  grep -qF -- "$text" "$work/refusal" || fail "$name: refused, but not for: $text" "$work/refusal"
  say "$name refused: $(grep -F -- "$text" "$work/refusal" | head -n 1 | cut -c3-200)"
}

quiet "${check[@]}" "$apk"
quiet "${aapt2[@]}" dump badging "$apk"
cat "$work/said" > "$work/readback"
quiet "${aapt2[@]}" dump xmltree --file AndroidManifest.xml "$apk"
cat "$work/said" >> "$work/readback"
while IFS= read -r line; do grep -qF -- "$line" "$work/readback" || fail "aapt2 does not read back: $line" "$work/readback"; done < "${given[readback]}"
say "the real APK is accepted, and aapt2 reads $(grep -c . "${given[readback]}") declared values back"

tree misaligned
pack "$work/misaligned" "$work/misaligned.raw"
quiet "${zipalign[@]}" -f 4 "$work/misaligned.raw" "$work/misaligned.aligned"
sign "$work/misaligned.aligned" "$work/misaligned.apk"
quiet "${apksigner[@]}" verify --min-sdk-version 28 "$work/misaligned.apk"
refused misaligned "$work/misaligned.apk" zipalign "$lib (BAD"

tree compressed
repack compressed --verbose
refused compressed "$work/compressed.apk" entries 'every entry must be stored, not compressed'

tree extra_file
mkdir -p "$work/extra_file/assets"
echo 'not declared' > "$work/extra_file/assets/extra.txt"
repack extra_file
refused extra_file "$work/extra_file.apk" entries 'unexpected entry assets/extra.txt'

declared() { quiet "${link[@]}" --manifest "$work/$1.xml" -o "$work/$1.base"; }
sed 's/android:versionCode="\([0-9]*\)"/android:versionCode="1\1"/' "${given[manifest]}" > "$work/other.xml"
declared other
refused other_manifest "$apk" manifest 'the manifest differs from the declaration' --declared "$work/other.base"

tree extra_export
cat "${given[wide]}" > "$work/extra_export/$lib"
repack extra_export
refused extra_export "$work/extra_export.apk" library 'exports [ANativeActivity_onCreate extra_symbol], expected [ANativeActivity_onCreate]'
echo other_entry > "$work/exports"
refused wrong_export "$apk" library 'exports [ANativeActivity_onCreate], expected [other_entry]' --exports "$work/exports"

quiet "${keytool[@]}" -genkeypair -keystore "$work/other.keystore" -storetype PKCS12 -storepass android -keypass android -alias otherkey \
  -keyalg RSA -keysize 2048 -validity 3650 -dname 'CN=another key'
sign "$apk" "$work/other_key.apk" "$work/other.keystore" otherkey
quiet "${apksigner[@]}" verify --min-sdk-version 28 "$work/other_key.apk"
refused other_key "$work/other_key.apk" signature 'signer certificate SHA-256 is ['

at=$(grep -obUaF ANativeActivity_onCreate "$apk" | sed -n '1s/:.*//p')
cat "$apk" > "$work/tampered.apk"
printf X | dd of="$work/tampered.apk" bs=1 seek="$at" conv=notrunc status=none
code=0
"${check[@]}" "$work/tampered.apk" > "$work/refusal" 2>&1 || code=$?
if [ "$code" != 1 ] || ! grep -q '^  \[signature\] apksigner verify refused it' "$work/refusal"; then
  fail "the signature does not catch one changed byte" "$work/refusal"
fi
say "tampered refused: $(grep '^  \[signature\]' "$work/refusal" | cut -c3-200)"

if [ -s "${given[classes]}" ]; then
  sed 1d "${given[classes]}" > "$work/fewer"
  refused extra_class "$apk" dex "unexpected class $(sed -n 1p "${given[classes]}")" --classes "$work/fewer"
  { cat "${given[classes]}"; echo org.example.Gone; } | sort > "$work/more"
  refused missing_class "$apk" dex 'missing class org.example.Gone' --classes "$work/more"
  tree corrupt_dex
  size=$(wc -c < "$work/corrupt_dex/classes.dex")
  byte=$(tail -c 1 "$work/corrupt_dex/classes.dex" | od -An -tu1 | tr -d ' ')
  printf '%b' "\\x$(printf %x $((byte ^ 255)))" | dd of="$work/corrupt_dex/classes.dex" bs=1 seek=$((size - 1)) conv=notrunc status=none
  repack corrupt_dex
  refused corrupt_dex "$work/corrupt_dex.apk" dex 'dexdump refused classes.dex'
  tree longer_dex
  printf '\0' >> "$work/longer_dex/classes.dex"
  repack longer_dex
  refused longer_dex "$work/longer_dex.apk" dex ' classes, its header says '
  tree no_dex
  rm -- "$work/no_dex/classes.dex"
  repack no_dex
  refused no_dex "$work/no_dex.apk" 'dex entries' 'missing entry classes.dex'
  tree extra_res
  echo '<x/>' > "$work/extra_res/res/xml/extra.xml"
  repack extra_res
  refused extra_res "$work/extra_res.apk" entries 'unexpected entry res/xml/extra.xml'
  sed '/<receiver/,/<\/receiver>/d' "${given[manifest]}" > "$work/fewer_receivers.xml"
  declared fewer_receivers
  refused undeclared_receiver "$apk" manifest 'the manifest differs from the declaration' --declared "$work/fewer_receivers.base"
fi
{ cat "$work/log"; echo "APK LAB PASSED"; } > "$out"
