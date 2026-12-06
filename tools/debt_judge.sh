#!/usr/bin/env bash
# tools/debt_judge.sh BATCH POLICY < TARGETS: for tools/debt.sh, `rigor judge structure` over the combined targets with POLICY (or an empty
# policy), in runs (tools/debt_batches.awk) of at most BATCH targets unless one package has more; a run never splits a package, and each
# directory of the second level (lib/fmt) starts a new run, so a target added elsewhere moves no other target to another run. Prints every
# finding as a JSON line, its paths from the root of the tree (a generated header: buck-out/v2/gen/CELL/gen/...), but `missing-dep-facts`
# for a dependency measured in another run, and a finding `unit-not-scanned` for each line
# of $work/failed.tsv.
# Reads work, out and programs. A judge that does not run stops it (exit 2).
# shellcheck disable=SC2154 # work, tree, out, cell, programs, resources and sysroot come from tools/debt.sh
set -euo pipefail
export LC_ALL=C
batch=$1 policy=$2
mangled() { tr '/:' '__' <<< "$1"; }
cut -f1 | while IFS= read -r label; do
  if [ -f "$work/tree/$out/modules/$(mangled "$label").json" ]; then echo "$label"; fi
done > "$work/judged.txt"
runs=$work/runs
rm -rf "$runs"
awk -v limit="$batch" -v prefix="$work/batch" -f "$(dirname "$0")/debt_batches.awk" "$work/judged.txt"
for labels in "$work"/batch.*; do
  [ -e "$labels" ] || continue
  run=$runs/${labels##*.}
  mkdir -p "$run/structure" "$run/tree"
  while IFS= read -r label; do cp "$work/tree/$out/modules/$(mangled "$label").json" "$run/structure/"; done < "$labels"
  jq -R -s -c 'split("\n") | map(select(length > 0)) | {every: ., header_only: [], modules: ., built: .}' "$labels" > "$run/plan.json"
  if [ -n "$policy" ]; then cp "$policy" "$run/policy.toml"; else : > "$run/policy.toml"; fi
  echo '{"gate": "structure", "inputs": {"plan": "plan.json", "policy": "policy.toml", "structure": "structure", "tree": "tree"}, "schema": 1}' > "$run/manifest.json"
  code=0
  "$programs/rigor" judge structure --inputs "$run/manifest.json" --root "$run" --out "$run/out.json" > "$run/said" 2>&1 || code=$?
  if [ "$code" -gt 1 ]; then echo "debt_judge.sh: the judge stopped on ${labels##*/}: $(tail -n 1 "$run/said")" >&2; exit 2; fi
  jq -c --rawfile known "$work/judged.txt" --arg tree "$work/tree/" '($known | split("\n") | map({(.): true}) | add) as $measured
    | .findings[] | select(.rule != "missing-dep-facts" or ($measured[.dep] | not))
    | walk(if type == "string" then split($tree) | join("") else . end)' "$run/out.json"
done
jq -R -c 'split("\t") | {rule: "unit-not-scanned", severity: "error", module: .[0], file: .[1], detail: .[2]}' "$work/failed.tsv"
