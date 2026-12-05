"""The rule of a `c_fuzz` run (T126, P003 W6): the fuzz run is a build action with declared outputs; the test only reads its
verdict. `fuzz_run` of rules/fuzz.bzl is the macro in front of it; the rule keeps the kind `fuzz_run` the grade reads.

The action does, in this order: (1) *replay* of every corpus file of the product, one process per file, in the order of
their sha256 (a crash here is a regression); (2) the *budget*: `-seed=1 -runs=N` seeded with the corpus. N is a number of
runs, never a time, and both phases run under `setarch -R`, so the action repeats and stays cacheable. Outputs: `report`, `crash` (the reproducer),
`verdict`, `stats.json` (`rigor fuzz` reads it) and `replayed` (the sha256 of every corpus file that was replayed).
The sanitizer settings are `sanitizer_env_lines` of rules/ctest.bzl, never weakened. See docs/fuzz.md.
"""

load("@gate//rules:ctest.bzl", "sanitizer_env_lines")
load("@gate//rules:structure.bzl", "CSources")
load("@gate//rules:fuzz_nightly.bzl", "NIGHTLY_KEEP", "NIGHTLY_REPORT", "NIGHTLY_SEEDS", "nightly_dict")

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
    return ctx.actions.write(
        "run.sh",
        [
            "set -u",
            'bin="$1"; report="$2"; crash="$3"; verdict="$4"; stats="$5"; replayed_out="$6"; sym="$7"; runs="$8"; unnamed="$9"; shift 9',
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
            # 2. budget: -seed=1 -runs=N seeded with the corpus.
            # The run repeats: `setarch -R` turns address randomisation off (libFuzzer keeps pointer values and code
            # addresses in its compare tables), and the corpus is given as `-seed_inputs=@<list>`, not as a directory that
            # libFuzzer would read again every second. The list names copies called by their sha256, in that order.
            "set --",
            'if [ "$ncorp" -gt 0 ]; then',
            '  mkdir -p "$work/seed"',
            '  while IFS= read -r line; do [ -n "$line" ] && cp "${line#* }" "$work/seed/${line%% *}"; done < "$work/manifest"',
            '  cut -d" " -f1 "$work/manifest" | uniq | sed "s|^|$work/seed/|" | paste -sd, - > "$work/seeds" || exit 1',
            '  set -- -seed_inputs=@"$work/seeds"',
            "fi",
        ] + (NIGHTLY_SEEDS if ctx.attrs.nightly else []) + [
            'if [ "$phase" = budget ] && [ "$nunnamed" -eq 0 ]; then',
            '  setarch -R "$bin" -seed=1 -runs="$runs" -print_final_stats=1 -artifact_prefix="$work/" "$@" >>"$work/stdout.txt" 2>>"$raw" || rc=$?',
            "fi",
            # The verdict is written here, after the target exited: nothing the target or its log says
            # can change it. A clean run needs exit 0, libFuzzer's own completion line, and a corpus that grew beyond one unit
            # during the budget (the last `DONE` status line): a harness that keeps every input out of the corpus, or lets
            # the fuzzer make only one kind of input, never grows it.
            'v="fail rc=$rc"',
            "corp=\"$(sed -n 's/^#[0-9]*[[:space:]]*DONE .* corp: \\([0-9]*\\)\\/.*/\\1/p' \"$raw\" | tail -n 1)\"",
            'if [ "$rc" -eq 0 ] && [ "$nunnamed" -eq 0 ] && [ "${corp:-0}" -gt 1 ] && grep -q "^Done $runs runs in " "$raw"; then v=pass; fi',
            'echo "$v" > "$verdict"',
        ] + (NIGHTLY_KEEP if ctx.attrs.nightly else []) + [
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
            # runs_done: the executed units of the budget run (a crash prints them too); 0 for a crash in the replay.
            'done_runs=0',
            'if [ "$phase" = budget ]; then',
            "  n=\"$(sed -n 's/^stat::number_of_executed_units: *//p' \"$raw\" | tail -n 1)\"",
            '  [ -n "$n" ] && done_runs=$((n + 0))',
            "fi",
            'printf \'{"corpus_files":%s,"phase":"%s","replayed":%s,"reproducer_sha256":"%s","runs_done":%s}\\n\' "$ncorp" "$phase" "$replayed" "$rsha" "$done_runs" > "$stats"',
            "{",
            '  echo "fuzz: -seed=1 -runs=$runs verdict: $v"',
            '  [ "$ncorp" -gt 0 ] && echo "replay: $replayed of $ncorp corpus files"',
            '  [ "$nunnamed" -gt 0 ] && echo "seeds: $nunnamed file(s) of a seed directory of this package are not in corpus, for example $(head -n 1 "$unnamed"): the budget did not run; list every one (docs/fuzz.md)"',
            '  [ "$rc" -eq 0 ] && [ "$nunnamed" -eq 0 ] && [ "${corp:-0}" -le 1 ] && [ "$phase" = budget ] && echo "corpus: ${corp:-0} unit(s) at the end of the budget; a pass needs more than one"',
            '  [ -n "$rname" ] && echo "reproducer: $rname (the crash output; feed it to the fuzz binary to replay)"',
        ] + (NIGHTLY_REPORT if ctx.attrs.nightly else []) + [
            "  grep -E '" + _KEEP + "' \"$raw\" | grep -Ev '" + _DROP + "' | sed -E \"s|$cwd/||g; s|$here/||g; s/^==[0-9]+==/==PID==/; s/0x[0-9a-fA-F]{6,}/0xADDR/g\"",
            '} > "$report"',
            'rm -rf "$work"',
        ],
        is_executable = True,
    )

def _fuzz_run_impl(ctx: AnalysisContext) -> list[Provider]:
    binary = ctx.attrs.binary[DefaultInfo].default_outputs[0]
    report = ctx.actions.declare_output("report.txt")
    crash = ctx.actions.declare_output("crash")
    verdict = ctx.actions.declare_output("verdict")
    stats = ctx.actions.declare_output("stats.json")
    replayed = ctx.actions.declare_output("replayed.txt")
    nightly = {}
    env = {}
    if ctx.attrs.nightly:
        nightly["dict"] = nightly_dict(ctx)
        nightly["kept"] = ctx.actions.declare_output("kept", dir = True)
        kept_list = ctx.actions.write("kept.txt", ctx.attrs.kept, with_inputs = True)
        env = {"FUZZ_DICT": nightly["dict"], "FUZZ_KEPT": kept_list, "FUZZ_KEPT_OUT": nightly["kept"].as_output()}
    ctx.actions.run(
        cmd_args(
            ["/bin/sh", _run_script(ctx), binary, report.as_output(), crash.as_output(), verdict.as_output(), stats.as_output(), replayed.as_output(), ctx.attrs._symbolizer[RunInfo], str(ctx.attrs.runs), ctx.actions.write("unnamed_seeds.txt", ctx.attrs.unnamed_seeds)],
            ctx.attrs.corpus,
            hidden = ctx.attrs.kept,
        ),
        env = env,
        category = "fuzz_run",
    )
    check = ctx.actions.write(
        "check.sh",
        [
            'v="$(cat "$1")" || exit 1',
            'cat "$2"',
            '[ "$v" = pass ] || { echo "fuzz: FAILED ($v)"; exit 1; }',
            'echo "fuzz: passed"',
        ],
        is_executable = True,
    )
    return [
        DefaultInfo(
            default_output = report,
            other_outputs = [crash, verdict, stats, replayed] + nightly.values(),
            sub_targets = {
                "crash": [DefaultInfo(default_output = crash)],
                "replayed": [DefaultInfo(default_output = replayed)],
                "report": [DefaultInfo(default_output = report)],
                "stats": [DefaultInfo(default_output = stats)],
                "verdict": [DefaultInfo(default_output = verdict)],
            } | {key: [DefaultInfo(default_output = value)] for key, value in nightly.items()},
        ),
        ExternalRunnerTestInfo(
            type = "custom",
            command = ["/bin/sh", check, verdict, report],
            labels = ["c_fuzz"],
        ),
    ]

fuzz_run = rule(
    impl = _fuzz_run_impl,
    attrs = {
        "binary": attrs.dep(),
        "corpus": attrs.list(attrs.source(), default = []),
        "runs": attrs.int(),
        # The files of the package's seed directories that `corpus` leaves out (the macro `fuzz_run`): the run fails while there are any.
        "unnamed_seeds": attrs.list(attrs.string(), default = []),
        # Nightly only (rules/fuzz_nightly.bzl): the macro sets these at `rigor.fuzz_tier=nightly` and leaves them unset at merge.
        "dict_sources": attrs.list(attrs.dep(providers = [CSources]), default = []),
        "kept": attrs.list(attrs.source(), default = []),
        "nightly": attrs.bool(default = False),
        "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
    },
)
