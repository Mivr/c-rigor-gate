#!/usr/bin/env bash
# Self-test of the schema mutation engine (T124, T142; docs/mutate-schema.md): `c_mutants_schema` beside `c_mutants`.
# Builds the modules of selftest/mutate_schema/m with both engines and requires
#   1. every class disagreement between v1 and the schema engine to be explained (zero unexplained), and the classed
#      mutants to be the ones v1 runs, plus (T143, standalone = "unsettled") those with a stated reason
#      (selftest/mutate_schema/classed.py),
#   2. the generator's accounting to show each reason a mutant can leave the schema (constant context, string that
#      initialises an array, type change, schema-unviable by bisection) and `unreached` mutants,
#   3. (T142, selftest/mutate_schema/check.py) a mutant that spins for ever to be stopped at the CPU limit, in the
#      test's process and in a process of another session, and then left to the v1 path instead of being stopped
#      again in its next test; a mutant that sleeps to be stopped at the wall-clock backstop; orphans to be reaped; no process of a schema binary to be alive after the build; the stop at the
#      first failed check to record what v1 records, within an action and from one test group to the next; the
#      report not to depend on the batch size; the confirm modes to settle what they say,
#   4. a changed test to re-run only the actions of its own test group,
#   5. the schema engine's reports to be byte-identical when the whole run stage is made again (a fresh nonce in a
#      string of every test: a comment would not change the object).
# Needs bash, python3 (stdlib), tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_mutsch"
pkg="//selftest/scratch_mutsch/m"
out="$(mktemp -d)"
cleanup() { [ -d "$scratch" ] && mv "$scratch" "$out/scratch.moved"; return 0; }
trap cleanup EXIT
PY=(python3 -I -B)
MODULES=(elig pinned weak equiv multi macro attr lit rec fold hang doze brood second lazy)
VARIANTS=(pinned_schema_b4 pinned_schema_b1000 second_schema_nostop elig_schema_alone elig_schema_survivors hang_schema_survivors
          hang_schema_crashes lazy_schema_unsettled_crashes lazy_schema_unsettled_survivors lazy_schema_unsettled_none
          lazy_schema_all_limit_final lazy_schema_all_crashes lazy_schema_all_survivors lazy_schema_all_none)
TIMED=(hang brood doze lazy)

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
# path_of <log> <target name>: the report path a `--show-full-output` build printed
path_of() { awk -v t="$pkg:$2" '$1 == "root" t {print $2}' "$1" | tail -1; }

# stamp <nonce> [file...]: a new string in the given test sources (default: all), so that their objects change and
# no action that reads a test can come from a cache or from the daemon
stamp() {
    local nonce="$1" f; shift
    [ "$#" -gt 0 ] || set -- "$scratch"/m/*_test.c "$scratch"/m/far/*_test.c
    for f in "$@"; do
        sed -i '/^const char selftest_nonce\[\]/d' "$f"
        printf 'const char selftest_nonce[] = "%s";\n' "$nonce" >> "$f"
    done
}
# ran <build log> <out>: "<category> <identifier>" of every action that build executed (cache hits are not listed).
# The event log is named by the build id; buck2 may finish writing it a moment after the command has returned.
ran() {
    local id events="" tries=0
    id="$(sed -n 's/.*Build ID: \([0-9a-f-]*\).*/\1/p' "$1" | head -1)"
    [ -n "$id" ] || return 1
    while [ -z "$events" ] && [ "$tries" -lt 300 ]; do
        events="$(ls buck-out/v2/log/*_"$id"_events.pb.zst 2>/dev/null | head -1)"
        [ -n "$events" ] || { sleep 0.2; tries=$((tries + 1)); }
    done
    [ -n "$events" ] || return 1
    "${B[@]}" log what-ran "$events" 2>/dev/null \
        | awk -F'\t' 'NF >= 3 && $3 != "cache" { n = split($2, part, " \\("); sub(/\)$/, "", part[n]); print part[n] }' > "$2"
}
# collect <log> <dir>: copy the reports (and timing files) a `--show-full-output` build printed to <dir>/<target>.json
collect() {
    mkdir -p "$2"
    awk -v p="root$pkg:" 'index($1, p) == 1 { print substr($1, length(p) + 1), $2 }' "$1" | while read -r name path; do
        case "$name" in *"[timing]") name="${name%\[timing\]}.timing" ;; esac
        cp -f "$path" "$2/$name.json" || exit 1
    done
}

begin "unit tests of the kill-group logic (no build)"
"${PY[@]}" selftest/mutate_schema/unit_test.py > "$out/unit.log" 2>&1 || fail "$CUR" "$out/unit.log"

begin "set up the throwaway package from selftest/mutate_schema/m"
mkdir -p "$scratch"
cp -r selftest/mutate_schema/m "$scratch/m"
find "$scratch" -name '*.in' | while read -r f; do mv "$f" "${f%.in}"; done
stamp "$(date +%s%N)-a"

targets=()
schema_targets=()
for m in "${MODULES[@]}"; do targets+=("$pkg:${m}_v1"); schema_targets+=("$pkg:${m}_schema"); done
for v in "${VARIANTS[@]}"; do schema_targets+=("$pkg:$v"); done
for m in "${TIMED[@]}"; do schema_targets+=("$pkg:${m}_schema[timing]"); done
schema_targets+=("$pkg:hang_schema_survivors[timing]" "$pkg:hang_schema_crashes[timing]")

begin "build every module with v1 and with the schema engine"
t0=$SECONDS
run "$out/build1.log" build "${targets[@]}" "${schema_targets[@]}" --show-full-output || fail "$CUR: buck2 build failed" "$out/build1.log"
echo "    built in $((SECONDS - t0)) s"
collect "$out/build1.log" "$out/r1" || fail "$CUR: a report is missing"

begin "no process of a schema binary is alive after the build"
if pgrep -f '/schema/bin/' > "$out/alive.txt"; then fail "$CUR: processes left behind" "$out/alive.txt"; fi

begin "every disagreement between v1 and the schema engine is explained"
for m in "${MODULES[@]}"; do
    [ -f "$out/r1/${m}_v1.json" ] && [ -f "$out/r1/${m}_schema.json" ] || fail "$CUR: no report for $m"
    "${PY[@]}" mutate/schema/schema_compare.py compare --v1 "$out/r1/${m}_v1.json" --schema "$out/r1/${m}_schema.json" --strict \
        > "$out/cmp_$m.txt" || fail "$CUR: unexplained disagreement in $m" "$out/cmp_$m.txt"
    sed -n 1p "$out/cmp_$m.txt"
    "${PY[@]}" selftest/mutate_schema/classed.py "$out/r1/${m}_v1.json" "$out/r1/${m}_schema.json" \
        || fail "$CUR: $m: the classed mutants are not the ones v1 runs plus those with a stated reason"
done
# T143: the same on both values of `standalone` (classed.py: exactly the mutants v1 runs with "all"; with "unsettled"
# those plus the ones with a stated reason). Not for confirm = "none", whose mutants outside the schema stay unclassified.
for v in lazy_schema_unsettled_crashes lazy_schema_unsettled_survivors lazy_schema_all_limit_final \
         lazy_schema_all_crashes lazy_schema_all_survivors; do
    "${PY[@]}" selftest/mutate_schema/classed.py "$out/r1/lazy_v1.json" "$out/r1/$v.json" \
        || fail "$CUR: $v: the classed mutants are not the ones v1 runs plus those with a stated reason"
done

begin "the accounting: reasons, bisection, unreached mutants, baselines reproduced"
"${PY[@]}" - "$out/r1/elig_schema.json" <<'PYEOF' || fail "$CUR: the elig report is not as expected"
import json, sys
s = json.load(open(sys.argv[1]))["summary"]
need = {"constant-context": 1, "array-string-init": 1, "type-change": 1, "schema-unviable": 1}
for reason, least in need.items():
    if s["not_eligible"].get(reason, 0) < least:
        sys.exit("no mutant left the schema for %r: %r" % (reason, s["not_eligible"]))
if s["schema_classes"].get("unreached", 0) < 1 or not all(s["baseline_reproduced"].values()):
    sys.exit("expected unreached mutants and a reproduced baseline: %r" % s)
if s["schema_compiles"] < 2:
    sys.exit("the schema should have needed a search for its offenders: %r" % s)
outside = [m for m in json.load(open(sys.argv[1]))["mutants"] if m["status"] != "eligible"]
if not all("standalone" in m for m in outside) or s["unclassified"] != 0 \
        or s["confirmed"].get("not-in-schema", 0) != sum(1 for m in outside if m["standalone"]["v1"] == "live"):
    sys.exit("every mutant outside the schema is compiled standalone and, if v1 runs it, goes through the v1 path: %r" % s)
print("    elig:", s["status"], s["not_eligible"], s["schema_classes"], "confirmed", s["confirmed"],
      "schema compiles", s["schema_compiles"])
PYEOF

begin "T142: limits, the process tree, the stop rule, batches, confirm modes"
"${PY[@]}" selftest/mutate_schema/check.py "$out/r1" || fail "$CUR"

begin "a changed test re-runs only the kill actions of its own test group"
stamp "$(date +%s%N)-b" "$scratch/m/second_b_test.c"
run "$out/build_b.log" build "$pkg:second_schema" || fail "$CUR: buck2 build failed" "$out/build_b.log"
ran "$out/build_b.log" "$out/ran_b.txt" || fail "$CUR: no event log of the build"
stamp "$(date +%s%N)-far" "$scratch/m/far/second_far_test.c"
run "$out/build_far.log" build "$pkg:second_schema" || fail "$CUR: buck2 build failed" "$out/build_far.log"
ran "$out/build_far.log" "$out/ran_far.txt" || fail "$CUR: no event log of the build"
"${PY[@]}" - "$out/ran_b.txt" "$out/ran_far.txt" <<'PYEOF' || fail "$CUR"
import sys
def ran(path):
    found = {}
    for line in open(path, encoding="utf-8").read().splitlines():
        category, _, ident = line.partition(" ")
        found.setdefault(category, []).append(ident)
    return found
own, far = ran(sys.argv[1]), ran(sys.argv[2])
for name, got, group, test in (("an own test", own, "g0", "second_b_test"), ("the far test", far, "g1", "second_far_test")):
    kills = got.get("schema_kill", [])
    if not kills or not all(ident.endswith("/" + group) for ident in kills):
        sys.exit("after a change of %s the kill actions run were %r" % (name, kills))
    if not all(ident.endswith(test) for ident in got.get("schema_link", []) + got.get("schema_reach", [])) \
            or len(got.get("schema_link", [])) != 1:
        sys.exit("after a change of %s the links and reach runs were %r" % (name, got))
    for category in ("schema_gen", "mutant_compile", "mutant_compile_o0", "mutant_list"):
        if category in got:
            sys.exit("after a change of %s a %s action ran" % (name, category))
    print("    %s changed: %s" % (name, ", ".join("%d %s" % (len(v), k) for k, v in sorted(got.items()))))
PYEOF

begin "the whole run stage again with a fresh nonce: byte-identical schema reports"
stamp "$(date +%s%N)-c"
t0=$SECONDS
run "$out/build2.log" build "${schema_targets[@]}" --show-full-output || fail "$CUR: second buck2 build failed" "$out/build2.log"
echo "    built in $((SECONDS - t0)) s"
ran "$out/build2.log" "$out/ran2.txt" || fail "$CUR: no event log of the build"
kills="$(grep -c '^schema_kill ' "$out/ran2.txt")"
[ "$kills" -ge 20 ] || fail "$CUR: only $kills kill actions were executed again" "$out/ran2.txt"
collect "$out/build2.log" "$out/r2" || fail "$CUR: a report is missing"
for f in "$out"/r1/*_schema*.json; do
    case "$f" in *.timing.json) continue ;; esac
    cmp -s "$f" "$out/r2/$(basename "$f")" || fail "$CUR: $(basename "$f") differs between two builds"
done
echo "    $kills kill actions executed again; $(ls "$out"/r1/*_schema*.json | grep -vc timing) reports identical"
if pgrep -f '/schema/bin/' > "$out/alive.txt"; then fail "$CUR: processes left behind" "$out/alive.txt"; fi

echo "mutate_schema selftest: OK"
