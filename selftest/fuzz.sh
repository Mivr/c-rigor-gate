#!/usr/bin/env bash
# Self-test of c_fuzz (T024): the fuzz run is an RE action with a symbolized report and the crash
# input as a declared output. Needs only bash and tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
RIGOR=(gate/rigor)
RPLAT=toolchains//:linux_release
PLAT=toolchains//:linux_fuzz
scratch="selftest/scratch_fuzz"
pkg="//selftest/scratch_fuzz"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
# out_of <log> <target-fragment>: path printed by --show-output for that target
out_of() { awk -v t="$2" 'index($1, t) && /buck-out/ {print $2}' "$1" | tail -1; }
# actions executed by the last buck2 command (0 when everything came from a cache)
executed() { "${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -vc '^Showing\|^$'; }
# build_out <var> <target>: builds [sub]target, sets $var to its output file
build_out() {
  local var="$1" target="$2" log="$out/$step.log" p
  run "$log" build --target-platforms "$PLAT" "$target" --show-output || fail "$CUR: build $target failed" "$log"
  p="$(awk '/buck-out/ {print $2}' "$log" | tail -1)"
  [ -f "$p" ] || fail "$CUR: no output file for $target: '$p'" "$log"
  printf -v "$var" '%s' "$p"
}

mkdir -p "$scratch"
cp -R selftest/fuzz_product/. "$scratch/"

begin "heap overflow behind a 4-byte magic prefix: the test fails and the report names file:line function"
log="$out/heap.log"
if run "$log" test --target-platforms "$PLAT" "$pkg/heap:fz"; then fail "$CUR: the crashing target passed" "$log"; fi
grep -q "AddressSanitizer: heap-buffer-overflow" "$log" || fail "$CUR: wrong crash kind" "$log"
grep -Eq "in LLVMFuzzerTestOneInput selftest/scratch_fuzz/heap/fz_fuzz\.c:12:" "$log" || fail "$CUR: the frame is not symbolized as 'in LLVMFuzzerTestOneInput <file>:12'" "$log"
grep -Eq "SUMMARY: AddressSanitizer: heap-buffer-overflow selftest/scratch_fuzz/heap/fz_fuzz\.c:12:[0-9]+ in LLVMFuzzerTestOneInput" "$log" || fail "$CUR: SUMMARY lacks file:line function" "$log"

begin "heap: the crash input is a readable output that starts with the magic and replays the failure"
build_out heap_crash "$pkg/heap:fz[crash]"
build_out heap_report "$pkg/heap:fz[report]"
[ "$(head -c 4 "$heap_crash")" = "HEAP" ] || fail "$CUR: crash input does not start with HEAP: $(head -c 8 "$heap_crash" | od -c | head -1)"
grep -q "^reproducer: crash-" "$heap_report" || fail "$CUR: report does not name the reproducer"
if grep -Eq '/var/tmp|/home/|/data/|/tmp/|/worker|/execroot' "$heap_report"; then fail "$CUR: absolute path in the report: $(grep -E '/var/tmp|/home/|/data/|/tmp/|/worker|/execroot' "$heap_report" | head -3)"; fi
run "$out/bin.log" build --target-platforms "$PLAT" "$pkg/heap:fz__bin" --show-output || fail "$CUR: build binary" "$out/bin.log"
heap_bin="$(out_of "$out/bin.log" fz__bin)"
mkdir -p "$out/replay"
(cd "$out/replay" && "$root/$heap_bin" "$root/$heap_crash") > "$out/replay.log" 2>&1; rc=$?
[ "$rc" -ne 0 ] && grep -q "AddressSanitizer: heap-buffer-overflow" "$out/replay.log" || fail "$CUR: feeding the crash input back did not reproduce (rc $rc)" "$out/replay.log"
echo "  reproducer: $heap_crash"
echo "  --- example symbolized report ($heap_report) ---"; sed 's/^/  | /' "$heap_report"

begin "signed overflow behind a 4-byte magic prefix: UBSan report names file:line function; input replays"
log="$out/ubsan.log"
if run "$log" test --target-platforms "$PLAT" "$pkg/ubsan:fz"; then fail "$CUR: the crashing target passed" "$log"; fi
grep -Eq "selftest/scratch_fuzz/ubsan/fz_fuzz\.c:18:[0-9]+: runtime error: signed integer overflow" "$log" || fail "$CUR: no 'file:18: runtime error: signed integer overflow'" "$log"
grep -Eq "in LLVMFuzzerTestOneInput selftest/scratch_fuzz/ubsan/fz_fuzz\.c:18:" "$log" || fail "$CUR: the frame is not symbolized" "$log"
build_out ub_crash "$pkg/ubsan:fz[crash]"
[ "$(head -c 4 "$ub_crash")" = "OVER" ] || fail "$CUR: crash input does not start with OVER"
run "$out/bin.log" build --target-platforms "$PLAT" "$pkg/ubsan:fz__bin" --show-output || fail "$CUR: build binary" "$out/bin.log"
ub_bin="$(out_of "$out/bin.log" fz__bin)"
(cd "$out/replay" && "$root/$ub_bin" "$root/$ub_crash") > "$out/replay.log" 2>&1; rc=$?
[ "$rc" -ne 0 ] && grep -q "signed integer overflow" "$out/replay.log" || fail "$CUR: feeding the crash input back did not reproduce (rc $rc)" "$out/replay.log"

begin "clean fuzz target passes, with an empty crash output and a report that says so"
must_log="$out/clean.log"
run "$must_log" test --target-platforms "$PLAT" "$pkg/clean:fz" || fail "$CUR: clean target failed" "$must_log"
build_out clean_crash "$pkg/clean:fz[crash]"
build_out clean_report "$pkg/clean:fz[report]"
[ ! -s "$clean_crash" ] || fail "$CUR: a passing run has a non-empty crash output"
[ "$(cat "$clean_report")" = "fuzz: -seed=1 -runs=200000 verdict: pass" ] || fail "$CUR: unexpected clean report: $(cat "$clean_report")"

begin "two cold runs (fresh action keys) give byte-identical reports and crash inputs, for fail and for pass"
cp "$heap_report" "$out/heap.1"; cp "$heap_crash" "$out/heapc.1"
build_out ub_report "$pkg/ubsan:fz[report]"; cp "$ub_report" "$out/ub.1"; cp "$ub_crash" "$out/ubc.1"
cp "$clean_report" "$out/clean.1"; cp "$clean_crash" "$out/cleanc.1"
for k in heap ubsan clean; do printf 'const char fuzz_scratch_nonce[] = "%s";\n' "$(date +%s%N)-$$-$k" >> "$scratch/$k/fz_fuzz.c"; done
build_out heap_report2 "$pkg/heap:fz[report]"
echo "  cold build of heap:fz[report]: $(executed) actions executed (compile, link, fuzz_run)"
"${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -q 'fuzz_run' || fail "$CUR: the second cold run did not execute the fuzz action"
build_out heap_crash2 "$pkg/heap:fz[crash]"
build_out ub_report2 "$pkg/ubsan:fz[report]"; build_out ub_crash2 "$pkg/ubsan:fz[crash]"
build_out clean_report2 "$pkg/clean:fz[report]"; build_out clean_crash2 "$pkg/clean:fz[crash]"
cmp -s "$out/heap.1" "$heap_report2" || fail "$CUR: heap report differs between cold runs: $(diff "$out/heap.1" "$heap_report2" | head -5)"
cmp -s "$out/heapc.1" "$heap_crash2" || fail "$CUR: heap crash input differs between cold runs"
cmp -s "$out/ub.1" "$ub_report2" || fail "$CUR: ubsan report differs between cold runs: $(diff "$out/ub.1" "$ub_report2" | head -5)"
cmp -s "$out/ubc.1" "$ub_crash2" || fail "$CUR: ubsan crash input differs between cold runs"
cmp -s "$out/clean.1" "$clean_report2" || fail "$CUR: clean report differs between cold runs"
cmp -s "$out/cleanc.1" "$clean_crash2" || fail "$CUR: clean crash output differs between cold runs"
echo "  cold/cold: reports and crash inputs byte-identical (heap, ubsan, clean)"

begin "a crash behind the load address repeats: two cold runs give the same report and reproducer (setarch -R)"
build_out aslr_report "$pkg/aslr:fz[report]"; build_out aslr_crash "$pkg/aslr:fz[crash]"
grep -q "AddressSanitizer: heap-buffer-overflow" "$aslr_report" || fail "$CUR: the fuzzer did not find the crash" "$aslr_report"
cp "$aslr_report" "$out/aslr.1"; cp "$aslr_crash" "$out/aslrc.1"
printf 'const char fuzz_scratch_nonce[] = "%s";\n' "$(date +%s%N)-$$-aslr" >> "$scratch/aslr/fz_fuzz.c"
build_out aslr_report2 "$pkg/aslr:fz[report]"
"${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -q 'fuzz_run' || fail "$CUR: the second cold run did not execute the fuzz action"
build_out aslr_crash2 "$pkg/aslr:fz[crash]"
cmp -s "$out/aslrc.1" "$aslr_crash2" || fail "$CUR: the reproducer differs between cold runs: $(od -An -tx1 -N3 "$out/aslrc.1") against $(od -An -tx1 -N3 "$aslr_crash2")"
cmp -s "$out/aslr.1" "$aslr_report2" || fail "$CUR: the report differs between cold runs: $(diff "$out/aslr.1" "$aslr_report2" | head -5)"
echo "  cold/cold: the same reproducer $(od -An -tx1 -N3 "$aslr_crash2")"

begin "a warm rebuild executes 0 actions"
run "$out/warm.log" build --target-platforms "$PLAT" "$pkg/heap:fz[report]" "$pkg/ubsan:fz[report]" "$pkg/clean:fz[report]" "$pkg/heap:fz[crash]" "$pkg/ubsan:fz[crash]" "$pkg/clean:fz[crash]" || fail "$CUR" "$out/warm.log"
n="$(executed)"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on the warm build"
echo "  warm build: $n actions executed"

# ---- T126: corpus replay, the budget, and the judge (`rigor fuzz`) ------------------------------------------------
P=//selftest/scratch_fuzz
M_BUG="$P/lib:parse"; M_FIX="$P/libfixed:parse"; M_LONE="$P/lone:other"
# fuzz_out <var> <pkg> <sub>: path of $pkg:fz[sub] after building it in the fuzz mode
fuzz_out() {
  local var="$1" pkg="$2" sub="$3" log="$out/fo.$2.$3.log" fp
  run "$log" build --target-platforms "$PLAT" "$P/$pkg:fz[$sub]" --show-output || fail "$CUR: build $pkg[$sub]" "$log"
  fp="$(awk '/buck-out/ {print $2}' "$log" | tail -1)"; [ -f "$fp" ] || fail "$CUR: no output for $pkg[$sub]" "$log"
  printf -v "$var" '%s' "$fp"
}
# collect <dir> <pkg>...: the results directory of the judge for those fuzz packages
collect() {
  local dir="$1" pkg sub cpath sep="" idx="{"; shift; mkdir -p "$dir"
  for pkg in "$@"; do
    for sub in stats verdict report replayed crash; do
      fuzz_out cpath "$pkg" "$sub"
      case "$sub" in stats) cp -f "$cpath" "$dir/$pkg.stats.json";; *) cp -f "$cpath" "$dir/$pkg.$sub";; esac
    done
    idx="$idx$sep\"$P/$pkg:fz\":\"$pkg\""; sep=","
  done
  printf '%s}\n' "$idx" > "$dir/index.json"
}
# facts <dir> <target>...: the facts files (release mode) of those targets, copied into <dir>
facts() {
  local dir="$1" t n=0 p log="$out/facts.log"; shift; mkdir -p "$dir"
  for t in "$@"; do
    run "$log" build --target-platforms "$RPLAT" "$t" --show-output || fail "$CUR: facts build $t" "$log"
    p="$(awk '/buck-out/ {print $2}' "$log" | tail -1)"; [ -f "$p" ] || fail "$CUR: no facts for $t" "$log"
    n=$((n + 1)); cp -f "$p" "$dir/f$n.json"
  done
}
# judge <case> <expected-exit> <facts-dir> <results-dir> <policy> [regressions]: runs the judge twice; same bytes
judge() {
  local name="$1" want="$2" fd="$3" rd="$4" pol="$5" reg="${6:-}" rc args
  args=(fuzz --results "$rd" --policy "$pol" --facts "$fd")
  [ -n "$reg" ] && args+=(--regressions "$reg")
  for n in 1 2; do
    "${RIGOR[@]}" "${args[@]}" --out "$out/$name.$n.json" > "$out/$name.$n.txt" 2>&1; rc=$?
    [ "$rc" = "$want" ] || fail "$CUR: $name run $n exited $rc, wanted $want" "$out/$name.$n.txt"
  done
  cmp -s "$out/$name.1.json" "$out/$name.2.json" || fail "$CUR: $name: two judge runs differ"
  cmp -s "$out/$name.1.txt" "$out/$name.2.txt" || fail "$CUR: $name: two judge console outputs differ"
}
expect_rule() { grep -q "\"rule\":\"$2\"" "$out/$1.1.json" || fail "$CUR: $1: no finding $2" "$out/$1.1.txt"; }
expect_no_rule() { ! grep -q "\"rule\":\"$2\"" "$out/$1.1.json" || fail "$CUR: $1: unexpected finding $2" "$out/$1.1.txt"; }
policy() { printf '[module."%s"]\nfuzz = true\n' "$2" > "$1"; }

begin "corpus and budget: stats.json is exact for a pass, a budget crash and a replay crash"
build_out bb_stats "$P/bug_budget:fz[stats]"
grep -Eq '^\{"corpus_files":0,"phase":"budget","replayed":0,"reproducer_sha256":"[0-9a-f]{64}","runs_done":[0-9]+\}$' "$bb_stats" || fail "$CUR: bug_budget stats: $(cat "$bb_stats")"
build_out br_stats "$P/bug_replay:fz[stats]"
grep -Eq '^\{"corpus_files":2,"phase":"replay","replayed":[01],"reproducer_sha256":"[0-9a-f]{64}","runs_done":0\}$' "$br_stats" || fail "$CUR: bug_replay stats: $(cat "$br_stats")"
build_out fc_stats "$P/fixed_corpus:fz[stats]"
[ "$(cat "$fc_stats")" = '{"corpus_files":2,"phase":"budget","replayed":2,"reproducer_sha256":"","runs_done":200000}' ] || fail "$CUR: fixed_corpus stats: $(cat "$fc_stats")"
build_out fx_stats "$P/fixed:fz[stats]"
[ "$(cat "$fx_stats")" = '{"corpus_files":0,"phase":"budget","replayed":0,"reproducer_sha256":"","runs_done":200000}' ] || fail "$CUR: fixed stats: $(cat "$fx_stats")"
build_out br_report "$P/bug_replay:fz[report]"
grep -q "^replay: .* of 2 corpus files" "$br_report" && grep -q "heap-buffer-overflow" "$br_report" || fail "$CUR: bug_replay report: $(head -5 "$br_report")"
sha_regress="$(sha256sum "$scratch/bug_replay/corpus/regress-oob" | cut -d' ' -f1)"
grep -q "\"reproducer_sha256\":\"$sha_regress\"" "$br_stats" || fail "$CUR: the replay reproducer is not the corpus file"

begin "judge: the same bug found by the budget is fuzz-crash in phase budget"
collect "$out/r_budget" bug_budget
facts "$out/f_budget" "$P/lib:parse_facts" "$P/bug_budget:fz_facts"
policy "$out/p_bug.toml" "$M_BUG"
judge budget 1 "$out/f_budget" "$out/r_budget" "$out/p_bug.toml"
expect_rule budget fuzz-crash
grep -q '"phase":"budget"' "$out/budget.1.json" && grep -q '"top_frame":"parse_run selftest/scratch_fuzz/lib/parse.c:15:' "$out/budget.1.json" || fail "$CUR: crash finding lacks phase/top frame" "$out/budget.1.txt"

begin "judge: the same bug with its reproducer in the corpus is fuzz-crash in phase replay"
collect "$out/r_replay" bug_replay
facts "$out/f_replay" "$P/lib:parse_facts" "$P/bug_replay:fz_facts"
judge replay 1 "$out/f_replay" "$out/r_replay" "$out/p_bug.toml"
expect_rule replay fuzz-crash
grep -q '"phase":"replay"' "$out/replay.1.json" && grep -q "\"reproducer_sha256\":\"$sha_regress\"" "$out/replay.1.json" || fail "$CUR: replay finding lacks phase/sha" "$out/replay.1.txt"

begin "judge: the fixed parser passes (info for the empty corpus); with its old reproducer in the corpus it passes too"
collect "$out/r_fixed" fixed
facts "$out/f_fixed" "$P/libfixed:parse_facts" "$P/fixed:fz_facts"
policy "$out/p_fix.toml" "$M_FIX"
judge fixed 0 "$out/f_fixed" "$out/r_fixed" "$out/p_fix.toml"
expect_rule fixed fuzz-empty-corpus
collect "$out/r_fc" fixed_corpus
facts "$out/f_fc" "$P/libfixed:parse_facts" "$P/fixed_corpus:fz_facts"
printf '{"%s/fixed_corpus:fz":["%s"]}\n' "$P" "$sha_regress" > "$out/reg_ok.json"
judge fc 0 "$out/f_fc" "$out/r_fc" "$out/p_fix.toml" "$out/reg_ok.json"
expect_no_rule fc fuzz-empty-corpus

begin "judge: a regression list naming an input that is not in the replayed corpus is fuzz-regression-missing"
absent="$(printf 'absent' | sha256sum | cut -d' ' -f1)"
printf '{"%s/fixed_corpus:fz":["%s","%s"]}\n' "$P" "$sha_regress" "$absent" > "$out/reg_bad.json"
judge regress 1 "$out/f_fc" "$out/r_fc" "$out/p_fix.toml" "$out/reg_bad.json"
expect_rule regress fuzz-regression-missing
grep -q "\"sha256\":\"$absent\"" "$out/regress.1.json" && ! grep -q "\"sha256\":\"$sha_regress\"" "$out/regress.1.json" || fail "$CUR: wrong input named" "$out/regress.1.txt"

begin "judge: a harness that returns at once is fuzz-harness-no-call, and its run fails: the corpus never grows beyond one unit"
collect "$out/r_nocall" nocall
facts "$out/f_nocall" "$P/libfixed:parse_facts" "$P/nocall:fz_facts"
judge nocall 1 "$out/f_nocall" "$out/r_nocall" "$out/p_fix.toml"
expect_rule nocall fuzz-harness-no-call
expect_rule nocall fuzz-crash

begin "judge: a module with fuzz = true and no target is fuzz-missing; a required target without results is fuzz-not-run"
facts "$out/f_lone" "$P/lone:other_facts"
policy "$out/p_lone.toml" "$M_LONE"
mkdir -p "$out/r_none"; printf '{}\n' > "$out/r_none/index.json"
judge missing 1 "$out/f_lone" "$out/r_none" "$out/p_lone.toml"
expect_rule missing fuzz-missing
judge notrun 1 "$out/f_fixed" "$out/r_none" "$out/p_fix.toml"
expect_rule notrun fuzz-not-run

begin "two cold runs (fresh action keys) give byte-identical stats, verdicts and reports, for the budget and replay crashes"
for k in bug_budget bug_replay fixed_corpus; do
  for sub in stats report crash replayed; do fuzz_out cp_path "$k" "$sub"; cp -f "$cp_path" "$out/cold1.$k.$sub"; done
  printf 'const char fuzz_scratch_nonce[] = "%s";\n' "$(date +%s%N)-$$-$k" >> "$scratch/$k/fz_fuzz.c"
done
for k in bug_budget bug_replay fixed_corpus; do
  for sub in stats report crash replayed; do
    fuzz_out cp_path "$k" "$sub"
    cmp -s "$out/cold1.$k.$sub" "$cp_path" || fail "$CUR: $k[$sub] differs between cold runs: $(diff "$out/cold1.$k.$sub" "$cp_path" | head -5)"
  done
done
echo "  cold/cold: stats, reports, reproducers and replayed lists byte-identical"

begin "the budget by tier: 200000 runs at merge and without a tier, 2000000 at nightly; runs = 500000 is capped at merge"
mkdir -p "$scratch/tier"
cp "$scratch/clean/fz_fuzz.c" "$scratch/tier/fz_fuzz.c"
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"])' \
  'c_fuzz(name = "fz_declared", srcs = ["fz_fuzz.c"], runs = 500000)' > "$scratch/tier/BUCK"
# budget <tier or -> <target>: the `runs` the rule gets in that tier
budget() {
  local log="$out/tier.$1.log" config=()
  [ "$1" = - ] || config=(-c "rigor.fuzz_tier=$1")
  run "$log" cquery --target-platforms "$PLAT" "${config[@]}" "$2" --output-attribute runs || fail "$CUR: cquery $2 ($1)" "$log"
  grep -o '"runs": *[0-9]*' "$log" | grep -o '[0-9]*$'
}
for case in "- $pkg/tier:fz 200000" "merge $pkg/tier:fz 200000" "nightly $pkg/tier:fz 2000000" \
  "merge $pkg/tier:fz_declared 200000" "nightly $pkg/tier:fz_declared 500000"; do
  set -- $case
  got="$(budget "$1" "$2")"
  [ "$got" = "$3" ] || fail "$CUR: $2 at tier $1 has runs '$got', wanted $3"
done
if run "$out/tier.bad.log" cquery --target-platforms "$PLAT" -c rigor.fuzz_tier=weekly "$pkg/tier:fz"; then fail "$CUR: an unknown tier loaded"; fi
grep -q "rigor.fuzz_tier must be merge or nightly" "$out/tier.bad.log" || fail "$CUR: no message for an unknown tier" "$out/tier.bad.log"
echo "  runs: 200000 (no tier, merge), 2000000 (nightly); declared 500000: 200000 (merge), 500000 (nightly)"

begin "the time limit by tier: 600 s at merge and without a tier, 2700 s at nightly; rigor.fuzz_seconds lowers it and nothing raises it"
# seconds <config...>: the `seconds` the rule of $pkg/tier:fz gets with those settings
seconds() {
  local log="$out/seconds.log"
  run "$log" cquery --target-platforms "$PLAT" "$@" "$pkg/tier:fz" --output-attribute seconds || fail "$CUR: cquery seconds ($*)" "$log"
  grep -o '"seconds": *[0-9]*' "$log" | grep -o '[0-9]*$'
}
[ "$(seconds)" = 600 ] || fail "$CUR: no tier: $(seconds)"
[ "$(seconds -c rigor.fuzz_tier=merge)" = 600 ] || fail "$CUR: merge: $(seconds -c rigor.fuzz_tier=merge)"
[ "$(seconds -c rigor.fuzz_tier=nightly)" = 2700 ] || fail "$CUR: nightly: $(seconds -c rigor.fuzz_tier=nightly)"
[ "$(seconds -c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=5)" = 5 ] || fail "$CUR: lowered to 5"
for bad in "merge 601" "nightly 2701" "merge 0" "merge 5s"; do
  read -r tier given <<< "$bad"
  if run "$out/seconds.bad.log" cquery --target-platforms "$PLAT" -c "rigor.fuzz_tier=$tier" -c "rigor.fuzz_seconds=$given" "$pkg/tier:fz"; then
    fail "$CUR: rigor.fuzz_seconds=$given loaded at $tier"
  fi
  grep -q "rigor.fuzz_seconds must be a whole number of seconds" "$out/seconds.bad.log" || fail "$CUR: no message for $given at $tier" "$out/seconds.bad.log"
done
echo "  seconds: 600 (no tier, merge), 2700 (nightly), 5 when lowered; 601 at merge, 2701 at nightly, 0 and 5s refused"

begin "a run that reaches the time limit first stops there: the run passes, its report says so, and stats.json has the runs it did"
mkdir -p "$scratch/slow"
cat > "$scratch/slow/fz_fuzz.c" <<'SLOW'
#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_fuzz/sum/sum.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static volatile uint32_t g_sink;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t sum = sum_bytes(data, size);
    for (uint32_t i = 0; i < 300000; i++) {
        g_sink = g_sink + i;
    }
    g_sink = sum;
    return 0;
}
SLOW
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"], deps = ["//selftest/scratch_fuzz/sum:sum"])' > "$scratch/slow/BUCK"
slow=(-c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=3)
log="$out/slow.log"
run "$log" build --target-platforms "$PLAT" "${slow[@]}" "$pkg/slow:fz[stats]" "$pkg/slow:fz[report]" "$pkg/slow:fz[verdict]" --show-output ||
  fail "$CUR: build" "$log"
slow_stats="$(out_of "$log" "slow:fz[stats]")"; slow_report="$(out_of "$log" "slow:fz[report]")"; slow_verdict="$(out_of "$log" "slow:fz[verdict]")"
[ "$(cat "$slow_verdict")" = pass ] || fail "$CUR: verdict $(cat "$slow_verdict")" "$slow_report"
grep -Eq '^time: the budget stopped at the limit of 3 s after [0-9]+ of 200000 runs$' "$slow_report" || fail "$CUR: the report does not say that it stopped on time" "$slow_report"
done_runs="$(grep -o '"runs_done":[0-9]*' "$slow_stats" | grep -o '[0-9]*$')"
{ [ -n "$done_runs" ] && [ "$done_runs" -gt 0 ] && [ "$done_runs" -lt 200000 ]; } || fail "$CUR: runs_done '$done_runs': $(cat "$slow_stats")"
echo "  stopped after $done_runs of 200000 runs; the judge holds that against the policy's fuzz_runs (fuzz-short below it)"

begin "the supervisor traces the pinned libFuzzer from outside (#564): an honest run counts exactly its budget"
log="$out/counted.log"
run "$log" build --target-platforms "$PLAT" "$pkg/clean:fz[stats]" --show-output || fail "$CUR: build" "$log"
counted_stats="$(out_of "$log" "clean:fz[stats]")"
[ "$(cat "$counted_stats")" = '{"corpus_files":0,"phase":"budget","replayed":0,"reproducer_sha256":"","runs_done":200000}' ] ||
  fail "$CUR: the counted runs are not the budget (new names in libFuzzer?): $(cat "$counted_stats")"

begin "a harness that prints libFuzzer's lines for a finished budget and ends the run early: the supervisor counts the runs it did (#564)"
log="$out/forged.log"
run "$log" build --target-platforms "$PLAT" "$pkg/forged:fz[stats]" "$pkg/forged:fz[report]" --show-output || fail "$CUR: build" "$log"
forged_stats="$(out_of "$log" "forged:fz[stats]")"
done_runs="$(grep -o '"runs_done":[0-9]*' "$forged_stats" | grep -o '[0-9]*$')"
{ [ -n "$done_runs" ] && [ "$done_runs" -gt 0 ] && [ "$done_runs" -lt 1000 ]; } || fail "$CUR: runs_done '$done_runs': $(cat "$forged_stats")"
echo "  counted $done_runs runs, not the 200000 the harness printed"

begin "a target that never ends: at 60 s of its own time its unit is the product's hang, and the run fails with timeout in stats.json (#566)"
mkdir -p "$scratch/stuck"
cat > "$scratch/stuck/fz_fuzz.c" <<'STUCK'
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    for (;;) {
        pause();
    }
    return (int)(size + (data != NULL));
}
STUCK
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"])' > "$scratch/stuck/BUCK"
log="$out/stuck.log"
run "$log" build --target-platforms "$PLAT" -c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=1 "$pkg/stuck:fz[stats]" "$pkg/stuck:fz[report]" "$pkg/stuck:fz[verdict]" --show-output ||
  fail "$CUR: build" "$log"
stuck_stats="$(out_of "$log" "stuck:fz[stats]")"; stuck_report="$(out_of "$log" "stuck:fz[report]")"; stuck_verdict="$(out_of "$log" "stuck:fz[verdict]")"
[ "$(cat "$stuck_verdict")" = "fail rc=70" ] || fail "$CUR: verdict $(cat "$stuck_verdict")" "$stuck_report"
grep -q '"timeout":true' "$stuck_stats" || fail "$CUR: stats.json has no timeout: $(cat "$stuck_stats")"
grep -Eq '^timeout: a unit ran past the limit of 60 s; in the budget it ran [0-9]+ s of its own time' "$stuck_report" || fail "$CUR: the report does not say so" "$stuck_report"
echo "  $(grep '^timeout:' "$stuck_report")"

begin "a unit that blocks once: at 60 s of its own time it is the product's hang, in the budget, and the unit is kept (#566)"
log="$out/once.log"
run "$log" build --target-platforms "$PLAT" -c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=1 "$pkg/once:fz[stats]" "$pkg/once:fz[report]" "$pkg/once:fz[verdict]" --show-output ||
  fail "$CUR: build" "$log"
once_stats="$(out_of "$log" "once:fz[stats]")"; once_report="$(out_of "$log" "once:fz[report]")"; once_verdict="$(out_of "$log" "once:fz[verdict]")"
[ "$(cat "$once_verdict")" = "fail rc=70" ] || fail "$CUR: verdict $(cat "$once_verdict")" "$once_report"
grep -q '"timeout":true' "$once_stats" || fail "$CUR: stats.json has no timeout: $(cat "$once_stats")"
grep -Eq '"reproducer_sha256":"[0-9a-f]{64}"' "$once_stats" || fail "$CUR: the unit was not kept: $(cat "$once_stats")"
grep -Eq '^timeout: a unit ran past the limit of 60 s; in the budget it ran [0-9]+ s of its own time' "$once_report" || fail "$CUR: the report does not say so" "$once_report"
echo "  $(grep '^timeout:' "$once_report")"

begin "a harness whose own code grows the corpus: no grown unit reaches code of the product that an empty input does not, and the run fails (#572)"
mkdir -p "$scratch/alone"
cat > "$scratch/alone/fz_fuzz.c" <<'ALONE'
#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_fuzz/sum/sum.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static const uint8_t g_fixed[1] = {7};
static volatile uint32_t g_sink;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t seen = 0;
    for (size_t i = 0; i < size; i++) {
        seen += data[i] > 0x80U ? 1U : 0U;
    }
    g_sink = seen + sum_bytes(g_fixed, sizeof g_fixed);
    return 0;
}
ALONE
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"], deps = ["//selftest/scratch_fuzz/sum:sum"])' > "$scratch/alone/BUCK"
log="$out/alone.log"
run "$log" build --target-platforms "$PLAT" "$pkg/alone:fz[report]" "$pkg/alone:fz[verdict]" --show-output || fail "$CUR: build" "$log"
alone_report="$(out_of "$log" "alone:fz[report]")"; alone_verdict="$(out_of "$log" "alone:fz[verdict]")"
[ "$(cat "$alone_verdict")" = "fail rc=0" ] || fail "$CUR: verdict $(cat "$alone_verdict")" "$alone_report"
grep -q '^corpus: no unit the budget added reaches code of the product that an empty input does not' "$alone_report" || fail "$CUR: the report does not say so" "$alone_report"
echo "  $(grep '^corpus:' "$alone_report")"

begin "a product counter that takes a new branch on its second call: the empty input, run as often as a batch, reaches it too, and the run fails (#572)"
mkdir -p "$scratch/state"
cat > "$scratch/state/fz_fuzz.c" <<'STATE'
#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_fuzz/tick/tick.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static volatile uint32_t g_sink;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint32_t seen = 0;
    for (size_t i = 0; i < size; i++) {
        seen += data[i] > 0x80U ? 1U : 0U;
    }
    g_sink = seen + tick_next();
    return 0;
}
STATE
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"], deps = ["//selftest/scratch_fuzz/tick:tick"])' > "$scratch/state/BUCK"
log="$out/state.log"
run "$log" build --target-platforms "$PLAT" "$pkg/state:fz[report]" "$pkg/state:fz[verdict]" --show-output || fail "$CUR: build" "$log"
state_report="$(out_of "$log" "state:fz[report]")"; state_verdict="$(out_of "$log" "state:fz[verdict]")"
[ "$(cat "$state_verdict")" = "fail rc=0" ] || fail "$CUR: verdict $(cat "$state_verdict")" "$state_report"
grep -q '^corpus: no unit the budget added reaches code of the product that an empty input does not' "$state_report" || fail "$CUR: the report does not say so" "$state_report"
echo "  $(grep '^corpus:' "$state_report")"

begin "a harness whose grown units reach new code only in a fixture library under tests/: the run lists that file alone as reached (#572)"
mkdir -p "$scratch/kitgrow/tests"
cat > "$scratch/kitgrow/tests/kit.h" <<'KITH'
#ifndef KITGROW_KIT_H
#define KITGROW_KIT_H

#include <stddef.h>
#include <stdint.h>

uint32_t kit_scan(const uint8_t *data, size_t size);

#endif
KITH
cat > "$scratch/kitgrow/tests/kit.c" <<'KITC'
#include "selftest/scratch_fuzz/kitgrow/tests/kit.h"

uint32_t kit_scan(const uint8_t *data, size_t size) {
    uint32_t depth = 0;
    if (size > 0 && data[0] == 'K') {
        depth = 1;
        if (size > 1 && data[1] == 'I') {
            depth = 2;
            if (size > 2 && data[2] == 'T') {
                depth = 3;
            }
        }
    }
    return depth;
}
KITC
cat > "$scratch/kitgrow/fz_fuzz.c" <<'KITF'
#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_fuzz/kitgrow/tests/kit.h"
#include "selftest/scratch_fuzz/tick/tick.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static volatile uint32_t g_sink;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    g_sink = kit_scan(data, size) + tick_next();
    return 0;
}
KITF
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz", "c_library")' '' \
  'c_library(name = "kit", srcs = ["tests/kit.c"], headers = ["tests/kit.h"])' \
  'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"], deps = [":kit", "//selftest/scratch_fuzz/tick:tick"])' > "$scratch/kitgrow/BUCK"
log="$out/kitgrow.log"
run "$log" build --target-platforms "$PLAT" "$pkg/kitgrow:fz[report]" "$pkg/kitgrow:fz[verdict]" "$pkg/kitgrow:fz[reached]" --show-output || fail "$CUR: build" "$log"
kit_report="$(out_of "$log" "kitgrow:fz[report]")"; kit_verdict="$(out_of "$log" "kitgrow:fz[verdict]")"; kit_reached="$(out_of "$log" "kitgrow:fz[reached]")"
[ "$(cat "$kit_verdict")" = "pass" ] || fail "$CUR: verdict $(cat "$kit_verdict")" "$kit_report"
grep -q 'kitgrow/tests/kit\.c$' "$kit_reached" || fail "$CUR: the fixture's file is not reached" "$kit_reached"
[ "$(grep -cv 'kitgrow/tests/kit\.c$' "$kit_reached")" = 0 ] || fail "$CUR: a file other than the fixture's is reached" "$kit_reached"
echo "  reached: $(tr '\n' ' ' < "$kit_reached")"

echo "elapsed ${SECONDS}s"
echo "fuzz selftest: all $step steps passed"
