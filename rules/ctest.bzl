"""`<name>_results`: the JSON Lines a ctest binary produces, as a cacheable build artifact.

The test binary runs on RE with a fixed seed. The action succeeds whenever the binary ran
(exit 0: all passed, exit 1: some test failed) so the gate sees failures in the file, not as a
missing artifact. It fails when the binary could not run at all: exit status 2 (usage or
framework error), death by signal, or no results file.
"""

def sanitizer_env_lines(log_path = None):
    """Shell lines that export the hermetic symbolizer and the fatal sanitizer options.

    Expects `$sym` (absolute path of llvm-symbolizer). `log_path` is a shell expression, or None to
    leave reports on stderr. Shared by `<name>_results` and `fuzz_run`; never weaken these.
    """
    log = (":log_path=" + log_path) if log_path else ""
    return [
        "export ASAN_SYMBOLIZER_PATH=\"$sym\" LLVM_SYMBOLIZER_PATH=\"$sym\"",
        'common="symbolize=1:fast_unwind_on_malloc=0:strip_path_prefix=$(pwd)/' + log + '"',
        'export ASAN_OPTIONS="$common:halt_on_error=1:abort_on_error=0:detect_leaks=1:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1"',
        'export UBSAN_OPTIONS="$common:halt_on_error=1:abort_on_error=0:print_stacktrace=1"',
        'export LSAN_OPTIONS="$common"',
    ]

# Extra sealed options of the msan and tsan modes (`ctest_results` only; the san and release scripts are unchanged). `ctest`
# forks one process per test and the sanitizer log is read per pid, so `log_path` (in `$common`) is all the fork
# needs. `halt_on_error=1`: the first report ends the test process (exit 77), which `ctest` reports as a failure
# together with the log. `external_symbolizer_path` is the hermetic llvm-symbolizer (MSan does not read
# ASAN_SYMBOLIZER_PATH). TSan: exit 66; its frames print as `#N <func> <file>:<line>` unless `stack_trace_format` gives
# them the `#N 0x.. in <func> <file>:<line>` shape of the other sanitizers, which the `ctest` summary parses.
# A runtime that dies at start-up writes its CHECK to the sanitizer log, which nobody reads when the binary never got
# to run a test: on a failing exit the log goes to stderr, so the failure names its cause (selftest/sanmodes.sh).
_SHOW_LOG_ON_FAILURE = 'trap \'st=$?; [ "$st" -eq 0 ] || cat "$log".* 2>/dev/null >&2; exit "$st"\' EXIT'

MSAN_ENV_LINES = [
    _SHOW_LOG_ON_FAILURE,
    'export MSAN_OPTIONS="$common:external_symbolizer_path=$sym:halt_on_error=1:exitcode=77:abort_on_error=0:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1:print_stats=0"',
]

TSAN_ENV_LINES = [
    _SHOW_LOG_ON_FAILURE,
    'export TSAN_OPTIONS="$common:external_symbolizer_path=$sym:halt_on_error=1:exitcode=66:abort_on_error=0:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1:report_signal_unsafe=1:stack_trace_format=\'    #%n %p %F %L\'"',
]

def _ctest_results_impl(ctx: AnalysisContext) -> list[Provider]:
    binary = ctx.attrs.test[DefaultInfo].default_outputs[0]
    results = ctx.actions.declare_output("results.jsonl")
    san_report = ctx.actions.declare_output("san_report.txt")
    script = ctx.actions.write(
        "run.sh",
        [
            "set -u",
            'bin="$1"; out="$2"; report="$3"; sym="$4"',
            # Absolute paths: a test may chdir before a sanitizer report is written or symbolized.
            'here="$(cd "$(dirname "$out")" && pwd)"',
            'sym="$(cd "$(dirname "$sym")" && pwd)/$(basename "$sym")"',
            'log="$here/sanlog"',
            # Hermetic symbolizer (a declared input), symbolized stack traces, and every failure fatal.
            # The sanitizer logs go to "$log.<pid>"; the binary reads them per test, strips pids and
            # addresses, and puts them in the report. Keep these options in sync with docs/ctest.md.
        ] + sanitizer_env_lines('"$log"') + ctx.attrs.env_lines + [
            "rc=0",
            '"$bin" --seed 1 --out "$out" --san-log "$log" --san-report "$report" || rc=$?',
            # Exit 3: the farm starved a test (ctest.c, docs/ctest.md "Time limits"). No results; 75 tells the grade it is the farm's.
            'if [ "$rc" -eq 3 ]; then echo "ctest: the farm starved a test; this run is not kept" >&2; exit 75; fi',
            'if [ "$rc" -ne 0 ] && [ "$rc" -ne 1 ]; then',
            '  echo "ctest: test binary could not run (status $rc)" >&2; exit 1',
            "fi",
            '[ -s "$out" ] || { echo "ctest: no results written" >&2; exit 1; }',
            '[ -f "$report" ] || { echo "ctest: no sanitizer report written" >&2; exit 1; }',
        ],
        is_executable = True,
    )
    ctx.actions.run(
        cmd_args(["/bin/sh", script, binary, results.as_output(), san_report.as_output(), ctx.attrs._symbolizer[RunInfo]]),
        category = "ctest_results",
    )
    return [DefaultInfo(
        default_output = results,
        other_outputs = [san_report],
        sub_targets = {"san_report": [DefaultInfo(default_output = san_report)]},
    )]

ctest_results = rule(
    impl = _ctest_results_impl,
    attrs = {
        "test": attrs.dep(),
        "env_lines": attrs.list(attrs.string(), default = []),
        # The `threads` declaration of the `c_test` (T138): `rigor grade` reads it to know which tests have a tsan result.
        "threads": attrs.bool(default = False),
        "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
    },
)
