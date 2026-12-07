"""The rule of a `c_fuzz` run (T126, P003 W6): the fuzz run is a build action with declared outputs; the test only reads its
verdict. `fuzz_run` of rules/fuzz.bzl is the macro in front of it; the rule keeps the kind `fuzz_run` the grade reads.

The action does, in this order: (1) *replay* of every corpus file of the product, one process per file, in the order of
their sha256 (a crash here is a regression); (2) the *budget*: `-seed=1 -runs=N` seeded with the corpus. N is a number of
runs, never a time, and both phases run under `setarch -R`, so the action repeats and stays cacheable; `-max_total_time` of
the tier (rules/fuzz.bzl) is a hang guard: a run that reaches it is short of its budget, and the test and the judge say so.
Outputs: `report`, `crash` (the reproducer),
`verdict`, `stats.json` (`rigor fuzz` reads it) and `replayed` (the sha256 of every corpus file that was replayed).
The sanitizer settings are `sanitizer_env_lines` of rules/ctest.bzl, never weakened. See docs/fuzz.md.
"""

load("@gate//rules:ctest.bzl", "sanitizer_env_lines")

# Lines of the raw libFuzzer/sanitizer log that go into the report; everything else (progress
# lines with timings and RSS, module addresses, seeds of the mutation engine) varies or is noise.
_KEEP = "^==[0-9]+==ERROR|^ERROR: libFuzzer|^SUMMARY:|runtime error|^ +#[0-9]+ |^(READ|WRITE) of size|is located|^(allocated|freed) by|^0x[0-9a-f][0-9a-f],|^Base64:"

# Runtime-internal frames (libFuzzer, the sanitizer runtime, libc start-up) are noise for whoever fixes the product.
_DROP = "llvm-project/|/lib/x86_64-linux-gnu/|in __libc_start_main|in _start "

# The ASan options a harness could weaken through its own `__asan_default_options`: the environment is read after that
# function, so these values always win. Appended to the shared options of `sanitizer_env_lines` (a later key wins).
_FUZZ_ASAN = ":".join([
    "handle_segv=2",
    "handle_abort=2",
    "handle_sigill=2",
    "handle_sigbus=2",
    "handle_sigfpe=2",
    "poison_heap=1",
    "poison_partial=1",
    "poison_array_cookie=1",
    "replace_str=1",
    "replace_intrin=1",
    "report_globals=1",
    "detect_container_overflow=1",
    "alloc_dealloc_mismatch=1",
    "check_malloc_usable_size=1",
    "allocator_may_return_null=0",
    "allow_user_poisoning=1",
    "start_deactivated=0",
    "quarantine_size_mb=256",
    "exitcode=1",
    "log_path=stderr",
    "leak_check_at_exit=1",
])

def _run_script(ctx: AnalysisContext):
    return "\n".join(
        [
            "set -u",
            'bin="$1"; report="$2"; crash="$3"; verdict="$4"; stats="$5"; replayed_out="$6"; sym="$7"; runs="$8"; tier_runs="$9"; seconds="${10}"; unnamed="${11}"; shift 11',
            'here="$(cd "$(dirname "$report")" && pwd)"',
            'sym="$(cd "$(dirname "$sym")" && pwd)/$(basename "$sym")"',
            'cwd="$(pwd)"; work="$here/work"; raw="$work/raw.txt"',
            'rm -rf "$work"; mkdir -p "$work"',
            # The list has no newline after its last line: count lines, not newlines.
            'nunnamed="$(grep -c "" "$unnamed")"; nunnamed=$((nunnamed + 0))',
        ] + sanitizer_env_lines() + [
            'export ASAN_OPTIONS="$ASAN_OPTIONS:' + _FUZZ_ASAN + '"',
            # The corpus, sorted by content hash: the order does not depend on file names or on how the product
            # laid them out. The manifest has one `<sha256> <path>` line per file.
            ': > "$work/unsorted"; : > "$raw"; : > "$work/stdout.txt"',
            'for f in "$@"; do',
            '  h="$(sha256sum "$f")" || exit 1',
            '  printf \'%s %s\\n\' "${h%% *}" "$f" >> "$work/unsorted"',
            "done",
            'LC_ALL=C sort "$work/unsorted" > "$work/manifest" || exit 1',
            'ncorp="$(wc -l < "$work/manifest")"; ncorp=$((ncorp + 0))',
            # Without the personality call the run cannot repeat: no verdict, the action fails (docs/toolchain.md, the farm prerequisite).
            'setarch -R true || { echo "fuzz: setarch -R failed: the run cannot turn address randomisation off" >&2; exit 1; }',
            # 1. replay: every corpus file once (-runs=0), one process per file; the first crash stops the run. No memory
            # watch here: its thread can report a leak that does not exist when the process ends at the same moment.
            ': > "$replayed_out"; rc=0; replayed=0; phase=budget; failed=""',
            'while IFS= read -r line; do',
            '  [ -n "$line" ] || continue',
            '  rrc=0',
            '  setarch -R "$bin" -runs=0 -rss_limit_mb=0 -artifact_prefix="$work/" "${line#* }" >>"$work/stdout.txt" 2>>"$raw" || rrc=$?',
            '  if [ "$rrc" -ne 0 ]; then rc="$rrc"; phase=replay; failed="$line"; break; fi',
            '  replayed=$((replayed + 1)); echo "${line%% *}" >> "$replayed_out"',
            'done < "$work/manifest"',
            # 2. budget: -seed=1 -runs=N seeded with the corpus, for at most the seconds of the tier.
            # The run repeats: `setarch -R` turns address randomisation off (libFuzzer keeps pointer values and code
            # addresses in its compare tables), and the corpus is given as `-seed_inputs=@<list>`, not as a directory that
            # libFuzzer would read again every second. The list names copies called by their sha256, in that order.
            # -close_fd_mask=3: the target's standard output and error go nowhere; libFuzzer writes its report to its own copy.
            "set --",
            'if [ "$ncorp" -gt 0 ]; then',
            '  mkdir -p "$work/seed"',
            '  while IFS= read -r line; do [ -n "$line" ] && cp "${line#* }" "$work/seed/${line%% *}"; done < "$work/manifest"',
            '  cut -d" " -f1 "$work/manifest" | uniq | sed "s|^|$work/seed/|" | paste -sd, - > "$work/seeds" || exit 1',
            '  set -- -seed_inputs=@"$work/seeds"',
            "fi",
            # The units the budget adds to the corpus go to `grown`, a fresh directory that libFuzzer does not read again
            # (-reload=0), each named by the sha1 of its bytes.
            'mkdir "$work/grown"',
            'if [ "$phase" = budget ] && [ "$nunnamed" -eq 0 ]; then',
            '  setarch -R "$bin" -seed=1 -runs="$runs" -max_total_time="$seconds" -reload=0 -close_fd_mask=3 -print_final_stats=1 -artifact_prefix="$work/" "$@" "$work/grown" >>"$work/stdout.txt" 2>>"$raw" || rc=$?',
            "fi",
            # The verdict is written here, after the target exited. The target's own output is not evidence: its code runs
            # in the same process as libFuzzer and can print any line. A clean run needs exit 0 and at least one unit that
            # the budget added to the corpus, counted in `grown` (files whose name is the sha1 of their bytes): a harness
            # that keeps every input out of the corpus, or lets the fuzzer make only one kind of input, never adds one.
            # libFuzzer's completion line is required too, but is not enough on its own. It names the runs it did: the budget,
            # or fewer when it reached the hang guard first. Fewer is a pass of the run (nothing crashed), but not of the
            # target: the test and the judge hold the runs done (stats.json) against the budget (`fuzz-budget-short`). The
            # smallest completion line counts: the target can print a line of its own after libFuzzer's (an exit handler
            # runs after it), so a forged line can only lower the count.
            'v="fail rc=$rc"',
            "ran=\"$(sed -n 's/^Done \\([0-9][0-9]*\\) runs in .*/\\1/p' \"$raw\" | sort -n | head -n 1)\"",
            "grown=\"$(cd \"$work/grown\" && find . -maxdepth 1 -type f -exec sha1sum {} + | awk '{ n = $2; n = substr(n, 3); if ($1 == n) c += 1 } END { print c + 0 }')\" || exit 1",
            'if [ "$rc" -eq 0 ] && [ "$nunnamed" -eq 0 ] && [ "$grown" -gt 0 ] && [ -n "$ran" ] && [ "$ran" -le "$runs" ]; then v=pass; fi',
            'echo "$v" > "$verdict"',
            # The reproducer: libFuzzer's crash/timeout/oom/leak file (names are content hashes). A passing
            # run has an empty one, so a pass never varies. Slow-unit files are timing dependent: ignored.
            ': > "$crash"; rname=""; rsha=""',
            'if [ "$v" != pass ]; then',
            '  for f in "$work"/crash-* "$work"/timeout-* "$work"/oom-* "$work"/leak-*; do',
            '    [ -f "$f" ] && { cp "$f" "$crash"; rname="$(basename "$f")"; break; }',
            "  done",
            # libFuzzer writes no artifact for a corpus file that crashes the replay: the file is the reproducer.
            '  [ "$phase" = replay ] && [ -z "$rname" ] && { cp "${failed#* }" "$crash"; rname="corpus-${failed%% *}"; }',
            '  [ -n "$rname" ] && { h="$(sha256sum "$crash")" || exit 1; rsha="${h%% *}"; }',
            "fi",
            # runs_done: for a pass, the runs of libFuzzer's completion line (the budget, or fewer at the hang guard); for a
            # failed budget the executed units libFuzzer printed (the verdict is fail whatever they say); 0 for a crash in the
            # replay.
            'done_runs=0',
            'if [ "$v" = pass ]; then',
            '  done_runs="$ran"',
            'elif [ "$phase" = budget ]; then',
            "  n=\"$(sed -n 's/^stat::number_of_executed_units: *//p' \"$raw\" | tail -n 1)\"",
            '  [ -n "$n" ] && done_runs=$((n + 0))',
            "fi",
            'printf \'{"budget":%s,"corpus_files":%s,"phase":"%s","replayed":%s,"reproducer_sha256":"%s","runs_done":%s,"tier_budget":%s}\\n\' "$runs" "$ncorp" "$phase" "$replayed" "$rsha" "$done_runs" "$tier_runs" > "$stats"',
            "{",
            '  echo "fuzz: -seed=1 -runs=$runs verdict: $v"',
            '  [ "$ncorp" -gt 0 ] && echo "replay: $replayed of $ncorp corpus files"',
            '  [ "$v" = pass ] && [ "$ran" -lt "$runs" ] && echo "time: the run reached the hang guard of $seconds s after $ran of $runs runs: short of its budget (fuzz-budget-short)"',
            '  [ "$nunnamed" -gt 0 ] && echo "seeds: $nunnamed file(s) of a seed directory of this package are not in corpus, for example $(head -n 1 "$unnamed"): the budget did not run; list every one (docs/fuzz.md)"',
            '  [ "$rc" -eq 0 ] && [ "$nunnamed" -eq 0 ] && [ "$grown" -eq 0 ] && [ "$phase" = budget ] && echo "corpus: the budget added no unit to it; a pass needs at least one"',
            '  [ -n "$rname" ] && echo "reproducer: $rname (the crash output; feed it to the fuzz binary to replay)"',
            "  grep -E '" + _KEEP + "' \"$raw\" | grep -Ev '" + _DROP + "' | sed -E \"s|$cwd/||g; s|$here/||g; s/^==[0-9]+==/==PID==/; s/0x[0-9a-fA-F]{6,}/0xADDR/g\"",
            '} > "$report"',
            'rm -rf "$work"',
        ],
    )

def _fuzz_run_impl(ctx: AnalysisContext) -> list[Provider]:
    binary = ctx.attrs.binary[DefaultInfo].default_outputs[0]
    report = ctx.actions.declare_output("report.txt")
    crash = ctx.actions.declare_output("crash")
    verdict = ctx.actions.declare_output("verdict")
    stats = ctx.actions.declare_output("stats.json")
    replayed = ctx.actions.declare_output("replayed.txt")
    ctx.actions.run(
        cmd_args(
            ["/bin/sh", "-c", _run_script(ctx), "run.sh", binary, report.as_output(), crash.as_output(), verdict.as_output(), stats.as_output(), replayed.as_output(), ctx.attrs._symbolizer[RunInfo], str(ctx.attrs.runs), str(ctx.attrs.tier_runs), str(ctx.attrs.seconds), ctx.actions.write("unnamed_seeds.txt", ctx.attrs.unnamed_seeds)],
            ctx.attrs.corpus,
        ),
        category = "fuzz_run",
    )
    check = "\n".join(
        [
            'v="$(cat "$1")" || exit 1',
            'cat "$2"',
            '[ "$v" = pass ] || { echo "fuzz: FAILED ($v)"; exit 1; }',
            "budget=\"$(sed -n 's/.*\"budget\":\\([0-9]*\\).*/\\1/p' \"$3\")\"; ran=\"$(sed -n 's/.*\"runs_done\":\\([0-9]*\\).*/\\1/p' \"$3\")\"",
            '[ -n "$budget" ] && [ -n "$ran" ] && [ "$ran" -ge "$budget" ] || { echo "fuzz: FAILED (fuzz-budget-short: $ran of $budget runs)"; exit 1; }',
            'echo "fuzz: passed"',
        ],
    )
    return [
        DefaultInfo(
            default_output = report,
            other_outputs = [crash, verdict, stats, replayed],
            sub_targets = {
                "crash": [DefaultInfo(default_output = crash)],
                "replayed": [DefaultInfo(default_output = replayed)],
                "report": [DefaultInfo(default_output = report)],
                "stats": [DefaultInfo(default_output = stats)],
                "verdict": [DefaultInfo(default_output = verdict)],
            },
        ),
        ExternalRunnerTestInfo(
            type = "custom",
            command = ["/bin/sh", "-c", check, "check.sh", verdict, report, stats],
            labels = ["c_fuzz"],
        ),
    ]

fuzz_run = rule(
    impl = _fuzz_run_impl,
    attrs = {
        "binary": attrs.dep(),
        "corpus": attrs.list(attrs.source(), default = []),
        "runs": attrs.int(),
        # The budget of the grade's tier, which a target's `runs` lowers (stats.json `tier_budget`, docs/fuzz.md).
        "tier_runs": attrs.int(),
        # The longest the budget fuzzes, in seconds (`-max_total_time`): the tier's, from the macro `fuzz_run`.
        "seconds": attrs.int(),
        # The files of the package's seed directories that `corpus` leaves out (the macro `fuzz_run`): the run fails while there are any.
        "unnamed_seeds": attrs.list(attrs.string(), default = []),
        "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
    },
)
