"""The rule of a `c_fuzz` run (T126, P003 W6): the fuzz run is a build action with declared outputs; the test only reads its
verdict. `fuzz_run` of rules/fuzz.bzl is the macro in front of it; the rule keeps the kind `fuzz_run` the grade reads.

The action runs `fuzz_supervise` (native/fuzz), a gate tool that runs every fuzz process under `native/isolate`, counts the
runs itself and decides the result itself (#564). It does, in this order: (1) *replay* of every corpus file of the product,
one process per file, in the order of their sha256 (a crash here is a regression); (2) the *budget*: `-seed=1 -runs=N` seeded
with the corpus, for at most the seconds of the tier, with the fixed address layout. N is a number of runs, so the action
repeats and stays cacheable; `-max_total_time` of the tier (rules/fuzz.bzl) only stops a run that would outlast the grade's
quiet limit, and then the judge counts the runs it did. Outputs: `report`, `crash` (the reproducer), `verdict`,
`stats.json` (`rigor fuzz` reads it) and `replayed` (the sha256 of every corpus file that was replayed). The sanitizer
settings are `sanitizer_env_lines` of rules/ctest.bzl, never weakened. See docs/fuzz.md.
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
    return ctx.actions.write(
        "run.sh",
        [
            "set -u",
            'sup="$1"; bin="$2"; report="$3"; crash="$4"; verdict="$5"; stats="$6"; replayed_out="$7"; sym="$8"; runs="$9"; seconds="${10}"; unnamed="${11}"; harness="${12}"; reached_out="${13}"; shift 13',
            'here="$(cd "$(dirname "$report")" && pwd)"',
            'sym="$(cd "$(dirname "$sym")" && pwd)/$(basename "$sym")"',
            'cwd="$(pwd)"; work="$here/work"',
            'rm -rf "$work"',
        ] + sanitizer_env_lines() + [
            'export ASAN_OPTIONS="$ASAN_OPTIONS:' + _FUZZ_ASAN + '"',
            # The supervisor writes the verdict, the stats, the reproducer, the replayed list and the head of the report into
            # its work directory after every fuzz process is gone. Its exit 75 (the run outlasted the supervisor's own limit)
            # is the farm's; any other failure of the supervisor fails the action.
            '"$sup" "$bin" "$sym" "$work" "$runs" "$seconds" "$unnamed" "$harness" "$@" || exit $?',
            'cp "$work/verdict" "$verdict" && cp "$work/stats.json" "$stats" && cp "$work/crash" "$crash" && cp "$work/replayed.txt" "$replayed_out" || exit 1',
            'if [ -e "$work/reached.txt" ]; then cp "$work/reached.txt" "$reached_out" || exit 1; else : > "$reached_out" || exit 1; fi',
            "{",
            '  cat "$work/notes.txt"',
            '  [ -f "$work/report.txt" ] && grep -E \'' + _KEEP + '\' "$work/report.txt" | grep -Ev \'' + _DROP + '\' | sed -E "s|$cwd/||g; s|$here/||g; s/^==[0-9]+==/==PID==/; s/0x[0-9a-fA-F]{6,}/0xADDR/g"',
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
    reached = ctx.actions.declare_output("reached.txt")
    ctx.actions.run(
        cmd_args(
            ["/bin/sh", _run_script(ctx), ctx.attrs._supervisor[RunInfo], binary, report.as_output(), crash.as_output(), verdict.as_output(), stats.as_output(), replayed.as_output(), ctx.attrs._symbolizer[RunInfo], str(ctx.attrs.runs), str(ctx.attrs.seconds), ctx.actions.write("unnamed_seeds.txt", ctx.attrs.unnamed_seeds), ctx.actions.write("harness_srcs.txt", ctx.attrs.harness), reached.as_output()],
            ctx.attrs.corpus,
        ),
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
            other_outputs = [crash, verdict, stats, replayed, reached],
            sub_targets = {
                "crash": [DefaultInfo(default_output = crash)],
                "reached": [DefaultInfo(default_output = reached)],
                "replayed": [DefaultInfo(default_output = replayed)],
                "report": [DefaultInfo(default_output = report)],
                "stats": [DefaultInfo(default_output = stats)],
                "verdict": [DefaultInfo(default_output = verdict)],
            },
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
        # The longest the budget fuzzes, in seconds (`-max_total_time`): the tier's, from the macro `fuzz_run`.
        "seconds": attrs.int(),
        # The files of the package's seed directories that `corpus` leaves out (the macro `fuzz_run`): the run fails while there are any.
        "unnamed_seeds": attrs.list(attrs.string(), default = []),
        # The harness's own source files, by their paths in the cell: their blocks never count as code the units reach (#572).
        "harness": attrs.list(attrs.string(), default = []),
        "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
        "_supervisor": attrs.exec_dep(default = "gate//native:fuzz_supervise", providers = [RunInfo]),
    },
)
