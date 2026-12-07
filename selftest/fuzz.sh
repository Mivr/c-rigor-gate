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

# aslr_signature <file>: the crash input relative to the C library: the function's page minus the library's page, the write
# byte, and every byte after it
aslr_signature() {
  local -a b
  read -r -a b <<< "$(od -An -tu1 -N5 "$1")"
  [ "${#b[@]}" = 5 ] || return 1
  echo "$(( (b[0] + 256 * b[1] - b[2] - 256 * b[3]) & 65535 ))+${b[4]}+$(tail -c +6 "$1" | od -An -tx1 -v | tr -d ' \n')"
}
# aslr_base <file>: the library's page in the crash input
aslr_base() {
  local -a b
  read -r -a b <<< "$(od -An -tu1 -j2 -N2 "$1")"
  echo "$(( b[0] + 256 * b[1] ))"
}
# aslr_moved <file> <pages for the function> <pages for the library> <added to the write byte> <out>: the input as another
# memory layout would give it, or with another write byte; the bytes after the write byte are kept
aslr_moved() {
  local -a b
  read -r -a b <<< "$(od -An -tu1 -N5 "$1")"
  local p=$(( (b[0] + 256 * b[1] + $2) & 65535 )) l=$(( (b[2] + 256 * b[3] + $3) & 65535 )) w=$(( (b[4] + $4) & 255 ))
  { printf "$(printf '\\%03o\\%03o\\%03o\\%03o\\%03o' $((p & 255)) $((p >> 8)) $((l & 255)) $((l >> 8)) "$w")"; tail -c +6 "$1"; } > "$5"
}
# aslr_named <report> <crash>: the report names its reproducer by the sha1 of the crash input's bytes
aslr_named() { grep -qxF "reproducer: crash-$(sha1sum < "$2" | cut -d ' ' -f 1) (the crash output; feed it to the fuzz binary to replay)" "$1"; }
# aslr_hex <crash>: the crash input's bytes as libFuzzer prints them on one line
aslr_hex() { printf '0x%x,' $(od -An -v -tu1 "$1"); echo; }
# aslr_lines <crash>: the three lines of a report that name and print this crash input: its sha1 name, its bytes, its Base64
aslr_lines() {
  echo "reproducer: crash-$(sha1sum < "$1" | cut -d ' ' -f 1) (the crash output; feed it to the fuzz binary to replay)"
  aslr_hex "$1"
  echo "Base64: $(base64 -w 0 < "$1")"
}
# aslr_printed <report> <crash>: the report holds the three lines of its own crash input
aslr_printed() { [ "$(grep -cxF -f <(aslr_lines "$2") "$1")" = 3 ]; }
# aslr_body <report> <crash>: the report without the first copy of each of the three lines of its own crash input; every other
# line stays, a byte line or a Base64 line of other bytes too
aslr_body() { awk 'NR == FNR { own[$0]; next } ($0 in own) && !seen[$0]++ { next } { print }' <(aslr_lines "$2") "$1"; }
# aslr_same <report> <crash> <report> <crash>: the two reports are equal apart from the lines of each one's own crash input
aslr_same() { [ "$(aslr_body "$1" "$2")" = "$(aslr_body "$3" "$4")" ]; }
# aslr_relabel <report> <crash> <other crash> <out>: the report with the three lines of the crash input replaced by the other's
aslr_relabel() {
  awk 'FNR == 1 { f++ } f == 1 { from[FNR] = $0; next } f == 2 { to[from[FNR]] = $0; next } { print (($0 in to) ? to[$0] : $0) }' \
    <(aslr_lines "$2") <(aslr_lines "$3") "$1" > "$4"
}
# aslr_planted: the body comparison on planted reports. The first report as the moved layout would print it is equal; with a
# Base64 line of other bytes in place of its own, or with one more byte line of other bytes, it differs
aslr_planted() {
  local o="$out/aslr.1" oc="$out/aslrc.1" m="$out/aslr.layout" r="$out/aslr.relabel" w="$out/aslr.write"
  aslr_printed "$o" "$oc" || fail "$CUR: the report does not print its reproducer's name, bytes and Base64" "$o"
  aslr_relabel "$o" "$oc" "$m" "$r"
  ! cmp -s "$o" "$r" || fail "$CUR: the planted report of the moved layout is the first report"
  aslr_same "$o" "$oc" "$r" "$m" || fail "$CUR: the body comparison differs on the reproducer lines of another layout: $(diff "$o" "$r" | head -5)"
  awk -v own="Base64: $(base64 -w 0 < "$m")" -v other="Base64: $(base64 -w 0 < "$w")" '{ print ($0 == own ? other : $0) }' "$r" > "$out/aslr.b64"
  ! aslr_same "$o" "$oc" "$out/aslr.b64" "$m" || fail "$CUR: the body comparison misses a Base64 line of other bytes"
  awk -v own="$(aslr_hex "$m")" -v other="$(aslr_hex "$w")" '{ print } $0 == own { print other }' "$r" > "$out/aslr.bytes"
  ! aslr_same "$o" "$oc" "$out/aslr.bytes" "$m" || fail "$CUR: the body comparison misses one more byte line of other bytes"
}
# aslr_differs <file> <what>: fails unless the file's signature differs from the found input's
aslr_differs() { [ "$(aslr_signature "$1")" != "$sig1" ] || fail "$CUR: the signature misses $2"; }

begin "a crash behind the load address repeats: two cold runs give the same report, and the same reproducer relative to the C library (setarch -R)"
build_out aslr_report "$pkg/aslr:fz[report]"; build_out aslr_crash "$pkg/aslr:fz[crash]"
grep -q "AddressSanitizer: heap-buffer-overflow" "$aslr_report" || fail "$CUR: the fuzzer did not find the crash" "$aslr_report"
cp "$aslr_report" "$out/aslr.1"; cp "$aslr_crash" "$out/aslrc.1"
sig1="$(aslr_signature "$out/aslrc.1")" || fail "$CUR: the reproducer is shorter than 5 bytes"
aslr_moved "$out/aslrc.1" -2 -2 0 "$out/aslr.layout"
[ "$(aslr_signature "$out/aslr.layout")" = "$sig1" ] || fail "$CUR: the signature changes when the whole library moves"
aslr_moved "$out/aslrc.1" 1 0 0 "$out/aslr.page"; aslr_differs "$out/aslr.page" "a page of shift inside the library"
aslr_moved "$out/aslrc.1" 0 1 0 "$out/aslr.base"; aslr_differs "$out/aslr.base" "another library base"
aslr_moved "$out/aslrc.1" 0 0 8 "$out/aslr.write"; aslr_differs "$out/aslr.write" "a write byte 8 apart"
{ cat "$out/aslrc.1"; printf 'a'; } > "$out/aslr.longer"; aslr_differs "$out/aslr.longer" "one more byte"
{ cat "$out/aslrc.1"; printf 'b'; } > "$out/aslr.otherb"
[ "$(aslr_signature "$out/aslr.longer")" != "$(aslr_signature "$out/aslr.otherb")" ] || fail "$CUR: the signature misses a changed byte after the write byte"
aslr_planted
printf 'const char fuzz_scratch_nonce[] = "%s";\n' "$(date +%s%N)-$$-aslr" >> "$scratch/aslr/fz_fuzz.c"
build_out aslr_report2 "$pkg/aslr:fz[report]"
"${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -q 'fuzz_run' || fail "$CUR: the second cold run did not execute the fuzz action"
build_out aslr_crash2 "$pkg/aslr:fz[crash]"
grep -q "AddressSanitizer: heap-buffer-overflow" "$aslr_report2" || fail "$CUR: the second cold run did not find the crash" "$aslr_report2"
sig2="$(aslr_signature "$aslr_crash2")" || fail "$CUR: the second reproducer is shorter than 5 bytes"
raw="$(od -An -tx1 -N16 "$out/aslrc.1") against $(od -An -tx1 -N16 "$aslr_crash2")"
if [ "$(aslr_base "$out/aslrc.1")" = "$(aslr_base "$aslr_crash2")" ]; then
  cmp -s "$out/aslrc.1" "$aslr_crash2" || fail "$CUR: the reproducer differs between cold runs on the same layout: $raw"
  cmp -s "$out/aslr.1" "$aslr_report2" || fail "$CUR: the report differs between cold runs: $(diff "$out/aslr.1" "$aslr_report2" | head -5)"
  how="byte for byte, on the same layout"
else
  [ "$sig1" = "$sig2" ] || fail "$CUR: the reproducer differs between cold runs relative to the C library: $sig1 against $sig2 (raw $raw)"
  aslr_named "$out/aslr.1" "$out/aslrc.1" || fail "$CUR: the first report does not name its own reproducer" "$out/aslr.1"
  aslr_named "$aslr_report2" "$aslr_crash2" || fail "$CUR: the second report does not name its own reproducer" "$aslr_report2"
  aslr_same "$out/aslr.1" "$out/aslrc.1" "$aslr_report2" "$aslr_crash2" ||
    fail "$CUR: the report differs between cold runs beyond its reproducer: $(diff <(aslr_body "$out/aslr.1" "$out/aslrc.1") \
      <(aslr_body "$aslr_report2" "$aslr_crash2") | head -5)"
  how="relative to the C library, on two layouts; the reports differ only where they name and print it"
fi
echo "  cold/cold: the same reproducer $how, $sig2 (raw $raw)"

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
grep -Eq '^\{"budget":200000,"corpus_files":0,"phase":"budget","replayed":0,"reproducer_sha256":"[0-9a-f]{64}","runs_done":[0-9]+,"tier_budget":200000\}$' "$bb_stats" || fail "$CUR: bug_budget stats: $(cat "$bb_stats")"
build_out br_stats "$P/bug_replay:fz[stats]"
grep -Eq '^\{"budget":200000,"corpus_files":2,"phase":"replay","replayed":[01],"reproducer_sha256":"[0-9a-f]{64}","runs_done":0,"tier_budget":200000\}$' "$br_stats" || fail "$CUR: bug_replay stats: $(cat "$br_stats")"
build_out fc_stats "$P/fixed_corpus:fz[stats]"
[ "$(cat "$fc_stats")" = '{"budget":200000,"corpus_files":2,"phase":"budget","replayed":2,"reproducer_sha256":"","runs_done":200000,"tier_budget":200000}' ] || fail "$CUR: fixed_corpus stats: $(cat "$fc_stats")"
build_out fx_stats "$P/fixed:fz[stats]"
[ "$(cat "$fx_stats")" = '{"budget":200000,"corpus_files":0,"phase":"budget","replayed":0,"reproducer_sha256":"","runs_done":200000,"tier_budget":200000}' ] || fail "$CUR: fixed stats: $(cat "$fx_stats")"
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

begin "the budget by tier: 200000 runs at merge and without a tier, 2000000 at nightly; runs = 500000 is capped at merge, runs = 10000 is the floor"
mkdir -p "$scratch/tier"
cp "$scratch/clean/fz_fuzz.c" "$scratch/tier/fz_fuzz.c"
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"])' \
  'c_fuzz(name = "fz_declared", srcs = ["fz_fuzz.c"], runs = 500000)' 'c_fuzz(name = "fz_floor", srcs = ["fz_fuzz.c"], runs = 10000)' > "$scratch/tier/BUCK"
# budget <tier or -> <target>: the `runs` the rule gets in that tier
budget() {
  local log="$out/tier.$1.log" config=()
  [ "$1" = - ] || config=(-c "rigor.fuzz_tier=$1")
  run "$log" cquery --target-platforms "$PLAT" "${config[@]}" "$2" --output-attribute runs || fail "$CUR: cquery $2 ($1)" "$log"
  grep -o '"runs": *[0-9]*' "$log" | grep -o '[0-9]*$'
}
for case in "- $pkg/tier:fz 200000" "merge $pkg/tier:fz 200000" "nightly $pkg/tier:fz 2000000" \
  "merge $pkg/tier:fz_declared 200000" "nightly $pkg/tier:fz_declared 500000" "merge $pkg/tier:fz_floor 10000" "nightly $pkg/tier:fz_floor 10000"; do
  set -- $case
  got="$(budget "$1" "$2")"
  [ "$got" = "$3" ] || fail "$CUR: $2 at tier $1 has runs '$got', wanted $3"
done
if run "$out/tier.bad.log" cquery --target-platforms "$PLAT" -c rigor.fuzz_tier=weekly "$pkg/tier:fz"; then fail "$CUR: an unknown tier loaded"; fi
grep -q "rigor.fuzz_tier must be merge or nightly" "$out/tier.bad.log" || fail "$CUR: no message for an unknown tier" "$out/tier.bad.log"
mkdir -p "$scratch/floor"
cp "$scratch/clean/fz_fuzz.c" "$scratch/floor/fz_fuzz.c"
printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' 'c_fuzz(name = "fz", srcs = ["fz_fuzz.c"], runs = 9999)' > "$scratch/floor/BUCK"
if run "$out/floor.log" cquery --target-platforms "$PLAT" "$pkg/floor:fz"; then fail "$CUR: runs = 9999 loaded"; fi
grep -q 'c_fuzz: `runs` must be an integer in \[10000, 2000000\], got 9999' "$out/floor.log" || fail "$CUR: no message for runs = 9999" "$out/floor.log"
rm -rf "$scratch/floor"
echo "  runs: 200000 (no tier, merge), 2000000 (nightly); declared 500000: 200000 (merge), 500000 (nightly); 10000 loads, 9999 is refused"

begin "the hang guard by tier: 600 s at merge and without a tier, 3300 s at nightly; rigor.fuzz_seconds lowers it and nothing raises it"
# seconds <config...>: the `seconds` the rule of $pkg/tier:fz gets with those settings
seconds() {
  local log="$out/seconds.log"
  run "$log" cquery --target-platforms "$PLAT" "$@" "$pkg/tier:fz" --output-attribute seconds || fail "$CUR: cquery seconds ($*)" "$log"
  grep -o '"seconds": *[0-9]*' "$log" | grep -o '[0-9]*$'
}
[ "$(seconds)" = 600 ] || fail "$CUR: no tier: $(seconds)"
[ "$(seconds -c rigor.fuzz_tier=merge)" = 600 ] || fail "$CUR: merge: $(seconds -c rigor.fuzz_tier=merge)"
[ "$(seconds -c rigor.fuzz_tier=nightly)" = 3300 ] || fail "$CUR: nightly: $(seconds -c rigor.fuzz_tier=nightly)"
[ "$(seconds -c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=5)" = 5 ] || fail "$CUR: lowered to 5"
for bad in "merge 601" "nightly 3301" "merge 0" "merge 5s"; do
  read -r tier given <<< "$bad"
  if run "$out/seconds.bad.log" cquery --target-platforms "$PLAT" -c "rigor.fuzz_tier=$tier" -c "rigor.fuzz_seconds=$given" "$pkg/tier:fz"; then
    fail "$CUR: rigor.fuzz_seconds=$given loaded at $tier"
  fi
  grep -q "rigor.fuzz_seconds must be a whole number of seconds" "$out/seconds.bad.log" || fail "$CUR: no message for $given at $tier" "$out/seconds.bad.log"
done
echo "  seconds: 600 (no tier, merge), 3300 (nightly), 5 when lowered; 601 at merge, 3301 at nightly, 0 and 5s refused"

begin "a run that reaches the hang guard before its budget is fuzz-budget-short, never a pass, also when the harness prints a completion line of its own; with runs = 10000 it passes with fuzz-budget-declared"
# slow_target <dir> <BUCK extra args> [forge]: a harness that calls the fixed parser and spins for each input, slow enough to reach a guard of 3 s
slow_target() {
  mkdir -p "$scratch/$1"
  {
    printf '%s\n' '#include <stddef.h>' '#include <stdint.h>' '#include <stdio.h>' '#include <stdlib.h>' '' \
      '#include "selftest/scratch_fuzz/libfixed/parse.h"' '' 'int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);' '' \
      'static volatile uint32_t g_sink;' ''
    [ "${3:-}" = forge ] && printf '%s\n' 'static int g_hooked;' '' 'static void forge(void) {' \
      '    fprintf(stderr, "Done 200000 runs in 1 second(s)\n");' '}' ''
    printf '%s\n' 'int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {'
    [ "${3:-}" = forge ] && printf '%s\n' '    if (!g_hooked) {' '        g_hooked = atexit(forge) == 0;' '    }'
    printf '%s\n' '    for (uint32_t i = 0; i < 300000; i++) {' '        g_sink = g_sink + i;' '    }' \
      '    g_sink = (uint32_t)parse_run(data, size);' '    return 0;' '}'
  } > "$scratch/$1/fz_fuzz.c"
  printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' "c_fuzz(name = \"fz\", srcs = [\"fz_fuzz.c\"], deps = [\"//selftest/scratch_fuzz/libfixed:parse\"]$2)" > "$scratch/$1/BUCK"
}
# slow_run <name> <exit of the judge> <config...>: builds $pkg/<name>:fz with that configuration and judges its results
slow_run() {
  local name="$1" want="$2" log="$out/$1.log" sub p; shift 2
  run "$log" build --target-platforms "$PLAT" "$@" "$pkg/$name:fz[stats]" "$pkg/$name:fz[verdict]" "$pkg/$name:fz[report]" "$pkg/$name:fz[replayed]" "$pkg/$name:fz[crash]" --show-output ||
    fail "$CUR: $name build" "$log"
  mkdir -p "$out/r_$name"
  for sub in stats verdict report replayed crash; do
    p="$(out_of "$log" "$name:fz[$sub]")"; [ -f "$p" ] || fail "$CUR: no $name $sub" "$log"
    case "$sub" in stats) cp -f "$p" "$out/r_$name/$name.stats.json";; *) cp -f "$p" "$out/r_$name/$name.$sub";; esac
  done
  printf '{"%s":"%s"}\n' "$P/$name:fz" "$name" > "$out/r_$name/index.json"
  [ "$(cat "$out/r_$name/$name.verdict")" = pass ] || fail "$CUR: $name verdict $(cat "$out/r_$name/$name.verdict")" "$out/r_$name/$name.report"
  facts "$out/f_$name" "$P/libfixed:parse_facts" "$P/$name:fz_facts"
  policy "$out/p_$name.toml" "$M_FIX"
  judge "$name" "$want" "$out/f_$name" "$out/r_$name" "$out/p_$name.toml"
}
runs_of() { grep -o "\"$2\":[0-9]*" "$out/r_$1/$1.stats.json" | grep -o '[0-9]*$'; }
slow=(-c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=3)
slow_target slow ""
slow_run slow 1 "${slow[@]}"
grep -Eq '^time: the run reached the hang guard of 3 s after [0-9]+ of 200000 runs: short of its budget \(fuzz-budget-short\)$' "$out/r_slow/slow.report" ||
  fail "$CUR: the report does not say that the run reached the hang guard" "$out/r_slow/slow.report"
done_runs="$(runs_of slow runs_done)"
{ [ -n "$done_runs" ] && [ "$done_runs" -gt 0 ] && [ "$done_runs" -lt 200000 ] && [ "$(runs_of slow budget)" = 200000 ]; } || fail "$CUR: slow stats: $(cat "$out/r_slow/slow.stats.json")"
expect_rule slow fuzz-budget-short
expect_no_rule slow fuzz-budget-declared
if run "$out/slow.test.log" test --target-platforms "$PLAT" "${slow[@]}" "$pkg/slow:fz"; then fail "$CUR: the test of a run short of its budget passed" "$out/slow.test.log"; fi
grep -q "fuzz: FAILED (fuzz-budget-short: $done_runs of 200000 runs)" "$out/slow.test.log" || fail "$CUR: the test does not say fuzz-budget-short" "$out/slow.test.log"
echo "  stopped at the guard after $done_runs of 200000 runs: fuzz-budget-short, and its test fails"
slow_target declared ", runs = 10000"
slow_run declared 0 -c rigor.fuzz_tier=merge -c rigor.fuzz_seconds=120
{ [ "$(runs_of declared runs_done)" = 10000 ] && [ "$(runs_of declared budget)" = 10000 ] && [ "$(runs_of declared tier_budget)" = 200000 ]; } ||
  fail "$CUR: declared stats: $(cat "$out/r_declared/declared.stats.json")"
expect_rule declared fuzz-budget-declared
expect_no_rule declared fuzz-budget-short
grep -q '"budget":10000,"rule":"fuzz-budget-declared","severity":"info","target":"//selftest/scratch_fuzz/declared:fz"' "$out/declared.1.json" ||
  fail "$CUR: the info finding does not name the target and its budget" "$out/declared.1.txt"
echo "  the same harness with runs = 10000: 10000 runs, PASS with fuzz-budget-declared"
slow_target forger "" forge
slow_run forger 1 "${slow[@]}"
forged="$(runs_of forger runs_done)"
{ [ -n "$forged" ] && [ "$forged" -lt 200000 ]; } || fail "$CUR: a harness that prints its own completion line after libFuzzer's set runs_done to '$forged'" "$out/r_forger/forger.report"
expect_rule forger fuzz-budget-short
echo "  a forged completion line after libFuzzer's: runs_done $forged, fuzz-budget-short"

echo "elapsed ${SECONDS}s"
echo "fuzz selftest: all $step steps passed"
