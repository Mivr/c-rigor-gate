#!/usr/bin/env bash
# tools/debt_judge.sh BATCH POLICY < TARGETS: for tools/debt.sh, `rigor judge structure` over the combined targets with POLICY (or an empty
# policy). The rules of one target are judged in runs (tools/debt_batches.awk) of at most BATCH targets unless one package has more; a run
# never splits a package, and each directory of the second level (lib/fmt) starts a new run. The rules across targets (CROSS below) are
# judged once more over every target together, with each target's facts trimmed to what those rules read: no `declared_types`, and only
# the external `names`. Prints every finding as a JSON line, its paths from the root of the tree (a generated header:
# buck-out/v2/gen/CELL/gen/...), and a finding `unit-not-scanned` for each line of $work/failed.tsv.
# Reads work, out and programs. A judge that does not run stops it (exit 2).
# shellcheck disable=SC2154 # work, tree, out, cell, programs, resources and sysroot come from tools/debt.sh
set -euo pipefail
export LC_ALL=C
batch=$1 policy=$2
cross='["duplicate-definition", "identifier-collision", "recursion", "indirect-cycle-possible", "platform-asserts-missing", "missing-dep-facts", "policy-module-without-facts"]'
trim='.units |= map(del(.declared_types) | if has("names") then .names |= map(select(.linkage == "external")) else . end)'
mangled() { tr '/:' '__' <<< "$1"; }

# judge RUN LABELS FILTER KEEP: one judge run over the targets of LABELS, each facts file through jq FILTER; prints the findings whose
# rule is (KEEP true) or is not (KEEP false) one of CROSS.
judge() {
  local run=$1 labels=$2 filter=$3 keep=$4 code=0
  mkdir -p "$run/structure" "$run/tree"
  while IFS= read -r label; do
    local facts="$work/tree/$out/modules/$(mangled "$label").json"
    if [ "$filter" = . ]; then cp "$facts" "$run/structure/"; else jq -c "$filter" "$facts" > "$run/structure/${facts##*/}"; fi
  done < "$labels"
  jq -R -s -c 'split("\n") | map(select(length > 0)) | {every: ., header_only: [], modules: ., built: .}' "$labels" > "$run/plan.json"
  if [ -n "$policy" ]; then cp "$policy" "$run/policy.toml"; else : > "$run/policy.toml"; fi
  echo '{"gate": "structure", "inputs": {"plan": "plan.json", "policy": "policy.toml", "structure": "structure", "tree": "tree"}, "schema": 1}' > "$run/manifest.json"
  "$programs/rigor" judge structure --inputs "$run/manifest.json" --root "$run" --out "$run/out.json" > "$run/said" 2>&1 || code=$?
  if [ "$code" -gt 1 ]; then echo "debt_judge.sh: the judge stopped on ${run##*/}: $(tail -n 1 "$run/said")" >&2; exit 2; fi
  jq -c --argjson cross "$cross" --argjson keep "$keep" --arg tree "$work/tree/" '.findings[]
    | select((.rule as $rule | $cross | index($rule) != null) == $keep)
    | walk(if type == "string" then split($tree) | join("") else . end)' "$run/out.json"
}

cut -f1 | while IFS= read -r label; do
  if [ -f "$work/tree/$out/modules/$(mangled "$label").json" ]; then echo "$label"; fi
done > "$work/judged.txt"
runs=$work/runs
rm -rf "$runs"
awk -v limit="$batch" -v prefix="$work/batch" -f "$(dirname "$0")/debt_batches.awk" "$work/judged.txt"
for labels in "$work"/batch.*; do
  [ -e "$labels" ] || continue
  judge "$runs/${labels##*.}" "$labels" . false
done
if [ -s "$work/judged.txt" ]; then judge "$runs/whole" "$work/judged.txt" "$trim" true; fi
jq -R -c 'split("\t") | {rule: "unit-not-scanned", severity: "error", module: .[0], file: .[1], detail: .[2]}' "$work/failed.tsv"
