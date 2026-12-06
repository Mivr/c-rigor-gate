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
        'export ASAN_OPTIONS="$common:halt_on_error=1:abort_on_error=0:detect_leaks=1:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1:' +
        _ASAN_KEPT + '"',
        'export UBSAN_OPTIONS="$common:halt_on_error=1:abort_on_error=0:print_stacktrace=1:exitcode=1"',
        'export LSAN_OPTIONS="$common:' + _LSAN_KEPT + '"',
    ]

# #583: every check the gate relies on is set here, at the value the pinned runtime defaults to, because the environment is
# read after a binary's own `__asan_default_options` (and the like) and so always wins over it. A product that defines such a
# hook is also the `symbols` finding `sanitizer-hook-defined`. `real_stack` tests turn detect_stack_use_after_return off
# after these lines (rules/c.bzl).
_ASAN_KEPT = ":".join([
    "detect_stack_use_after_return=1",
    "detect_stack_use_after_scope=1",
    "detect_odr_violation=2",
    "detect_container_overflow=1",
    "alloc_dealloc_mismatch=1",
    "allocator_may_return_null=0",
    "poison_heap=1",
    "poison_partial=1",
    "poison_array_cookie=1",
    "replace_str=1",
    "replace_intrin=1",
    "report_globals=1",
    "allow_user_poisoning=1",
    "start_deactivated=0",
    "leak_check_at_exit=1",
    "exitcode=1",
])
_LSAN_KEPT = "use_globals=1:use_stacks=1:use_registers=1:use_tls=1:exitcode=23"
_MSAN_KEPT = "poison_in_malloc=1:poison_in_free=1:poison_in_dtor=1:poison_heap_with_zeroes=0:poison_stack_with_zeroes=0:report_umrs=1:keep_going=0"
_TSAN_KEPT = ":".join([
    "report_bugs=1",
    "report_thread_leaks=1",
    "report_destroy_locked=1",
    "report_mutex_bugs=1",
    "report_atomic_races=1",
    "ignore_noninstrumented_modules=0",
    "ignore_interceptors_accesses=0",
    "force_seq_cst_atomics=0",
])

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
    'export MSAN_OPTIONS="$common:external_symbolizer_path=$sym:halt_on_error=1:exitcode=77:abort_on_error=0:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1:print_stats=0:' + _MSAN_KEPT + '"',
]

TSAN_ENV_LINES = [
    _SHOW_LOG_ON_FAILURE,
    'export TSAN_OPTIONS="$common:external_symbolizer_path=$sym:halt_on_error=1:exitcode=66:abort_on_error=0:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1:report_signal_unsafe=1:stack_trace_format=\'    #%n %p %F %L\':' + _TSAN_KEPT + '"',
]

def _ctest_results_impl(ctx: AnalysisContext) -> list[Provider]:
    binary = ctx.attrs.test[DefaultInfo].default_outputs[0]
    results = ctx.actions.declare_output("results.jsonl")
    san_report = ctx.actions.declare_output("san_report.txt")
    script = "\n".join(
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
    )
    ctx.actions.run(
        cmd_args(["/bin/sh", "-c", script, "run.sh", binary, results.as_output(), san_report.as_output(), ctx.attrs._symbolizer[RunInfo]]),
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
        # The `real_stack` declaration of the `c_test` (#583): `rigor grade` lists such a test and gives it no msan result.
        "real_stack": attrs.bool(default = False),
        "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
    },
)
