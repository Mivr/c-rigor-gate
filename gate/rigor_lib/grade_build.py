"""The `build` gate: build every `*_results` target in release and san, collect the artifacts.

Buck2 runs through the pinned wrapper `tools/buck2` of the gate checkout inside the tree (so
the same sha256 check applies), with the generated .buckconfig, on the RE farm. Whatever the
product wrote anywhere is not consulted. The daemon stays up for the later gates (#357): the head tree's is stopped
after its last command (`grade_witness._head_layout`), the witness tree's by `grade.run` at the end.
"""

import os
import re
import subprocess
from dataclasses import dataclass, field

from rigor_lib import build_judge, cells, grade_context, grade_judge, jsonio, judge_io, toolchain_verify
from rigor_lib.errors import InternalError

BUCK_TIMEOUT_SECONDS = 3600
RESULT_KIND = "ctest_results"
_LABEL = re.compile(re.escape(cells.DISPLAY) + r"//[A-Za-z0-9_./+-]*:[A-Za-z0-9_./+-]+")
_ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
_TAIL_CHARS = 4000


@dataclass
class TreeRun:
    """One tree the build and mutants steps work on, and where their outputs go."""
    tree: str                  # the tree Buck2 builds in
    work: str                  # directory for build reports and scratch files
    results: str = ""          # one <gate id>.json per gate
    test_results: str = ""     # per mode: a directory of *.jsonl
    mutants_reports: str = ""  # the mutants reports, one per module
    report_prefix: str = "build-report"   # build reports are <work>/<prefix>-<mode>.json
    built: dict = field(default_factory=dict)   # mode -> results directory, set for a clean build

    def report_path(self, name):
        return os.path.join(self.work, "%s-%s.json" % (self.report_prefix, name))


def head_run(g):
    """The TreeRun of the head tree, over the paths of the grading."""
    return TreeRun(g.tree, g.work, g.results, g.test_results, os.path.join(g.work, "mutants-reports"),
                   "build-report", g.built)


def run_buck(tree, args, compiles=True):
    """Run the pinned Buck2 in `tree`; returns (exit code, stdout text, stderr text).

    The `toolchain` gate (grade_toolchain) verifies the cached toolchain trees once, before any gate
    that compiles, and reports a mismatch; nothing here reports one. The first uncached `build` in a
    daemon that has not verified them (the witness tree's, or one started after `kill_daemon`) primes
    it the same way first (toolchain_verify), or it would re-unpack the archive; a tree keeps its
    daemon for the whole grade (#357), so that is once per daemon. That priming failing after the gate
    passed means the grader's toolchain changed during the grade: an internal error (exit 2), never a
    product finding. A build that compiles nothing (`compiles=False`: the judge actions of the graph engine, #364, which
    run on the worker's Python and use no toolchain) is not primed: a judge runs whatever `toolchain` says, as it does
    in process.
    """
    if compiles and toolchain_verify.needs_verification(args) and not grade_context.daemon_verified(tree):
        verify_daemon(tree)
    return _run_buck(tree, args)


def verify_daemon(tree):
    """Prime the daemon of `tree` with the verified toolchain trees, once; an internal error if they differ."""
    failure = toolchain_verify.prepare(_run_buck, tree)
    if failure is not None:
        raise InternalError("toolchain re-check failed after the toolchain gate: " + failure.message())
    grade_context.mark_daemon_verified(tree)


def _run_buck(tree, args):
    """The one place a grade talks to Buck2 (#361): a label of the product written for results (`root//...`) is given to
    Buck2 in the product cell's real name, and every label of that cell Buck2 prints comes back written for results
    (`cells`), so no gate sees the name. Buck2 runs in the product's directory (#402), so a pattern without a cell
    (`kind(x, //...)`) is the product cell's, as it was with the product at the tree's root; paths Buck2 prints stay
    relative to the tree."""
    cell = grade_context.tree_cell(tree)
    command = ["bash", os.path.join(tree, "gate", "tools", "buck2")] + [cells.buck_label(arg, cell) for arg in args]
    try:
        done = subprocess.run(command, cwd=grade_context.product_dir(tree), stdin=subprocess.DEVNULL, capture_output=True,
                              env=grade_context.sealed_env(os.path.dirname(tree)),
                              timeout=BUCK_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as exc:
        raise InternalError("cannot run buck2: %s" % exc) from exc
    return (done.returncode, cells.displayed(_ANSI.sub("", done.stdout.decode("utf-8", "replace")), cell),
            cells.displayed(_ANSI.sub("", done.stderr.decode("utf-8", "replace")), cell))


_TRANSPORT = re.compile(r"h2 protocol error|broken pipe|connection reset|transport error|connection closed|"
                        r"stream closed|error reading a body from connection", re.IGNORECASE)


def transport_failure(stderr):
    """Whether Buck2's stderr says the daemon or RE stream dropped (not that the build itself failed). The caller
    also checks that the build exited non-zero and left a target unbuilt; a compile or test failure has none of
    these texts and is never retried."""
    return _TRANSPORT.search(stderr) is not None


def result_targets(tree, flags=()):
    """Labels of every ctest_results target in the product, sorted. (code, labels, stderr)."""
    code, out, err = run_buck(tree, ["uquery", "kind(%s, //...)" % RESULT_KIND] + list(flags))
    if code != 0:
        return code, [], err
    labels = sorted(line.strip() for line in out.splitlines() if line.strip())
    for label in labels:
        if not _LABEL.fullmatch(label):
            raise InternalError("odd target label from buck2: %r" % label)
    return 0, labels, err


def action_counts(tree, event_log=None):
    """(executed, cached) action counts of the last Buck2 command, from `log what-ran`; of the command that wrote
    EVENT_LOG (`buck2 build --event-log PATH`) when given, which stays right while other commands run at once.

    Column 3 is the executor: `cache` for an action-cache hit, otherwise where it really ran.
    """
    lines = what_ran(tree, event_log)
    cached = sum(1 for _, executor in lines if executor == "cache")
    return len(lines) - cached, cached


def what_ran(tree, event_log=None):
    """[(identity, executor)] of every action of the last Buck2 command (of EVENT_LOG's when given), from `log what-ran`:
    the identity names the action's owner, its configuration and its category (`root//a:b (toolchains//:linux_san#..)
    (c_compile a.c)`), the executor is `cache` for an action-cache hit, otherwise where it really ran."""
    code, out, err = run_buck(tree, ["log", "what-ran"] + ([event_log] if event_log else []))
    if code != 0:
        raise InternalError("buck2 log what-ran failed: %s" % err.strip()[-500:])
    lines = []
    for line in out.splitlines():
        if not line.strip() or line.startswith("Showing"):
            continue
        fields = line.split("\t")
        if len(fields) < 4:
            raise InternalError("odd what-ran line: %r" % line)
        lines.append((fields[1], fields[2]))
    return lines


def read_report(path, tree):
    """The `results` of the build report of a build in `tree`, keyed by labels written for results (`root//...`, #361)."""
    if not os.path.isfile(path):
        return None
    document = jsonio.strict_loads(jsonio.read_bytes(path))
    if not isinstance(document, dict) or not isinstance(document.get("results"), dict):
        raise InternalError("odd build report")
    cell = grade_context.tree_cell(tree)
    results = {}
    for label, entry in document["results"].items():
        key = cells.displayed(label, cell)
        if key in results:
            raise InternalError("odd build report: %s twice" % key)
        results[key] = entry
    return results


def output_path(tree, label, entry):
    """The one artifact of a successful target, as a path checked to be inside buck-out."""
    outputs = entry.get("outputs", {}).get("DEFAULT", [])
    if len(outputs) != 1 or not isinstance(outputs[0], str):
        return None
    path = os.path.realpath(os.path.join(tree, outputs[0]))
    if not path.startswith(os.path.realpath(os.path.join(tree, "buck-out")) + os.sep):
        raise InternalError("%s: output outside buck-out: %s" % (label, outputs[0]))
    return path if os.path.isfile(path) else None


result_file_name = build_judge.result_file_name


def collect_outcomes(tree, labels, report_path, out_dir):
    """[[label, outcome]] of one mode's build (build_judge: built, failed, missing-output); copies each built
    target's results file into `out_dir`."""
    return collect_outcomes_from(tree, labels, read_report(report_path, tree), out_dir)


def collect_outcomes_from(tree, labels, results, out_dir):
    """`collect_outcomes` over the `results` of a build report (`read_report`; None for no report)."""
    outcomes = []
    os.makedirs(out_dir)
    for index, label in enumerate(labels):
        entry = (results or {}).get(label)
        if entry is None or entry.get("success") != "SUCCESS":
            outcomes.append([label, build_judge.FAILED])
            continue
        source = output_path(tree, label, entry)
        if source is None:
            outcomes.append([label, build_judge.MISSING])
            continue
        name = result_file_name(index, label)
        with open(os.path.join(out_dir, name), "xb") as handle:
            handle.write(jsonio.read_bytes(source))
        outcomes.append([label, build_judge.BUILT])
    return outcomes


def build_mode(run, uncached, mode, labels):
    """Build all labels in one mode. Returns (the mode's entry of the build status, the driver's metadata)."""
    report = run.report_path(mode)
    if os.path.lexists(report):
        os.unlink(report)
    # --uncached: no remote action-cache lookups or writes, so every action runs on a worker.
    flags = ["--no-remote-cache"] if uncached else []
    code, _, err = run_buck(run.tree, ["build", "--target-platforms", "toolchains//:linux_" + mode,
                                       "--keep-going", "--build-report", report] + flags + labels)
    executed, cached = action_counts(run.tree)
    driver = {"executed_actions": executed, "cached_actions": cached}
    out_dir = os.path.join(run.test_results, mode)
    entry = {"exit_code": code, "outcomes": collect_outcomes(run.tree, labels, report, out_dir)}
    if code != 0:
        driver["stderr_tail"] = err[-_TAIL_CHARS:]
    if build_judge.clean(mode, entry):
        run.built[mode] = out_dir
    return entry, driver


def plan_tree(run, uncached):
    """The planner of `build` for `run.tree`: query and build every results target in both modes. Returns (the build
    status build_judge reads, the driver's metadata: action counts and Buck2's stderr)."""
    code, labels, err = result_targets(run.tree)
    if code != 0:
        return {"query": "failed", "targets": [], "modes": {}}, {"stderr_tail": err[-_TAIL_CHARS:]}
    status, driver = {"query": "ok", "targets": labels, "modes": {}}, {}
    if not labels:
        return status, driver
    for mode in grade_context.MODES:
        status["modes"][mode], driver[mode] = build_mode(run, uncached, mode, labels)
    for counter in ("executed_actions", "cached_actions"):
        driver[counter] = sum(driver[m][counter] for m in grade_context.MODES)
    return status, driver


def build_tree(run, uncached):
    """The build of every results target of `run.tree` in both modes, judged; always a GateResult (the witness tree's
    build is judged this way too)."""
    status, driver = plan_tree(run, uncached)
    return judge_io.merged(build_judge.judge_status(status), driver)


def build_gate(g):
    if g.status.get("assemble") != "PASS":
        return None  # no trustworthy tree to build
    status, driver = plan_tree(head_run(g), g.args.uncached)
    path = grade_judge.write_plan(g, build_judge.GATE_ID, "status", status)
    return grade_judge.run(g, build_judge, {"status": path}, driver)
