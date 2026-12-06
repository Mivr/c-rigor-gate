#!/usr/bin/env bash
# tools/debt_report.sh BASELINE WRITTEN INFOS WITHOUTS < FINDINGS: for tools/debt.sh, the findings (JSON lines) by their keys.
# A key is RULE, MODULE, FILE, NAME (the function, else the name) and DETAIL: every other field but `line` and `value`, in canonical JSON,
# with `FILE.c:N` in a text read as `FILE.c`, so a key survives a line that moves. The baseline holds, per key, how many findings had it and
# the largest `value`: a finding is beyond it when its key is new, more frequent, or has a larger value. INFOS and WITHOUTS are lines of rules.
# Prints the findings beyond the baseline (all of them without one), then a count per rule; WRITTEN, when given, gets this run's baseline.
# Exit 0: no error finding beyond the baseline; 1: some.
set -euo pipefail
export LC_ALL=C
baseline=$1 written=$2 infos=$3 withouts=$4
keyed=$(mktemp "${TMPDIR:-/tmp}/debt-keys.XXXXXX")
trap 'rm -f -- "$keyed"' EXIT
jq -r --arg infos "$infos" --arg withouts "$withouts" '
  def unlined: if type == "string" then gsub("(?<f>\\.[ch]):[0-9]+"; "\(.f)")
               elif type == "array" then map(unlined) elif type == "object" then with_entries(.value |= unlined) else . end;
  ($infos | split("\n") | map(select(. != ""))) as $info | ($withouts | split("\n") | map(select(. != ""))) as $without
  | select((.rule | IN($without[])) | not)
  | select(.severity != "info" or (.rule | IN($info[])))
  | (.function // .name // "") as $name
  | (del(.rule, .severity, .module, .file, .line, .function, .name, .value) | unlined | tojson) as $detail
  | [.severity, .rule, (.module // ""), (.file // ""), $name, $detail, (.line // "" | tostring), (.value // "" | tostring)] | @tsv' > "$keyed"
if [ -n "$written" ]; then
  awk -F'\t' 'BEGIN { OFS = "\t" } { key = $2 OFS $3 OFS $4 OFS $5 OFS $6; count[key]++; if (!(key in most) || $8 + 0 > most[key]) most[key] = $8 + 0 }
    END { for (key in count) print count[key], most[key], key }' "$keyed" | sort -t$'\t' -k3 > "$written"
fi
awk -F'\t' -v baseline="$baseline" '
  BEGIN { OFS = "\t"; if (baseline != "") while ((getline line < baseline) > 0) { split(line, part, "\t"); key = part[3]; for (i = 4; i <= 7; i++) key = key OFS part[i]; allowed[key] = part[1]; most[key] = part[2] } }
  { key = $2 OFS $3 OFS $4 OFS $5 OFS $6; seen[key]++; total[$2]++
    beyond = baseline == "" || !(key in allowed) || seen[key] > allowed[key] || ($8 != "" && $8 + 0 > most[key] + 0)
    if (!beyond) next
    new[$2]++; if ($1 != "info") errors++
    print $2, $3, $4 ":" $7, $5, $6 ($8 != "" ? " value=" $8 : "") }
  END { for (rule in total) printf "count\t%s\t%d findings, %d beyond the baseline\n", rule, total[rule], new[rule]; exit errors > 0 ? 1 : 0 }' "$keyed"
