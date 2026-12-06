#!/usr/bin/env bash
# tools/debt_scan.sh JOBS: for the targets of $work/targets.tsv for tools/debt.sh, `rigor-scan structure_scan unit` of every source of the targets (JOBS at a time),
# `structure_scan combine` of each target into $out/modules. A source that does not scan goes to $work/failed.tsv
# (LABEL<TAB>SOURCE<TAB>the scanner's last line) and out of its target. Reads work, tree, out, cell, programs, resources and sysroot.
# shellcheck disable=SC2154 # work, tree, out, cell, programs, resources and sysroot come from tools/debt.sh
set -euo pipefail
export LC_ALL=C
jobs=$1
cd "$tree"
mangled() { tr '/:' '__' <<< "$1"; }
unit() { # unit LABEL SOURCE: one scan; its exit code beside it
  local result
  result="$out/units/$(mangled "$1")/$2.json"
  mkdir -p "${result%/*}"
  local -a compiler
  mapfile -d '' -t compiler < "$work/compiler"
  "$programs/rigor-scan" structure_scan unit --label "$1" --src "$2" --out "$result" \
    --system-root "$resources/include" --system-root "$sysroot/usr/include" \
    --vendor-marker /art/root/third_party/ --vendor-marker /tree/gate/third_party/ --gate-marker /tree/gate/rt/ --gate-marker /tree/gate/ctest/ \
    --cscan unread --product-cell "$cell" --product-root . -- "${compiler[@]}" > "$result.err" 2>&1
  echo $? > "$result.rc"
}
export -f unit mangled
awk -F'\t' '{ n = split($3, sources, ","); for (i = 1; i <= n; i++) print $1 "\t" sources[i] }' "$work/targets.tsv" > "$work/units.tsv"
# shellcheck disable=SC2016 # the script of bash has its own arguments
tr '\t' '\n' < "$work/units.tsv" | tr '\n' '\0' | xargs -0 -n 2 -P "$jobs" bash -c 'unit "$1" "$2"' unit
: > "$work/failed.tsv"
while IFS=$'\t' read -r label source; do
  result="$out/units/$(mangled "$label")/$source.json"
  if [ "$(cat "$result.rc")" != 0 ]; then printf '%s\t%s\t%s\n' "$label" "$source" "$(tail -n 1 "$result.err" | tr '\t' ' ')" >> "$work/failed.tsv"; fi
done < "$work/units.tsv"
known=$(cut -f1 "$work/units.tsv" | sort -u)
mkdir -p "$out/modules"
while IFS=$'\x1f' read -r label kind sources deps; do
  [ -n "$sources" ] || continue
  words=() units=()
  for dep in ${deps//,/ }; do if grep -qxF -- "$dep" <<< "$known"; then words+=(--dep "$dep"); fi; done
  for source in ${sources//,/ }; do
    result="$out/units/$(mangled "$label")/$source.json"
    if [ "$(cat "$result.rc")" = 0 ]; then words+=(--src "$source" --declared "$source"); units+=("$result"); fi
  done
  [ ${#units[@]} -gt 0 ] || continue
  module="$out/modules/$(mangled "$label").json"
  "$programs/rigor-scan" structure_scan combine --cscan unread --gate-cell gate --product-cell "$cell" --product-root . \
    --label "$label" --kind "$kind" --out "$module" "${words[@]}" "${units[@]}" > "$module.err" 2>&1 ||
    printf '%s\t%s\t%s\n' "$label" "" "combine: $(tail -n 1 "$module.err" | tr '\t' ' ')" >> "$work/failed.tsv"
done < <(tr '\t' '\037' < "$work/targets.tsv")
