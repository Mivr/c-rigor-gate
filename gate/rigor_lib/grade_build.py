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

from rigor_lib import cells, grade_context, jsonio, toolchain_verify
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding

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


def run_buck(tree, args):
    """Run the pinned Buck2 in `tree`; returns (exit code, stdout text, stderr text).

    The `toolchain` gate (grade_toolchain) verifies the cached toolchain trees once, before any gate
    that compiles, and reports a mismatch; nothing here reports one. The first uncached `build` in a
    daemon that has not verified them (the witness tree's, or one started after `kill_daemon`) primes
    it the same way first (toolchain_verify), or it would re-unpack the archive; a tree keeps its
    daemon for the whole grade (#357), so that is once per daemon. That priming failing after the gate
    passed means the grader's toolchain changed during the grade: an internal error (exit 2), never a
    product finding.
    """
    if toolchain_verify.needs_verification(args) and not grade_context.daemon_verified(tree):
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
    (`cells`), so no gate sees the name."""
    cell = grade_context.tree_cell(tree)
    command = ["bash", os.path.join(tree, "gate", "tools", "buck2")] + [cells.buck_label(arg, cell) for arg in args]
    try:
        done = subprocess.run(command, cwd=tree, stdin=subprocess.DEVNULL, capture_output=True,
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


def result_targets(tree):
    """Labels of every ctest_results target in the product, sorted. (code, labels, stderr)."""
    code, out, err = run_buck(tree, ["uquery", "kind(%s, //...)" % RESULT_KIND])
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
    code, out, err = run_buck(tree, ["log", "what-ran"] + ([event_log] if event_log else []))
    if code != 0:
        raise InternalError("buck2 log what-ran failed: %s" % err.strip()[-500:])
    executed = cached = 0
    for line in out.splitlines():
        if not line.strip() or line.startswith("Showing"):
            continue
        fields = line.split("\t")
        if len(fields) < 4:
            raise InternalError("odd what-ran line: %r" % line)
        if fields[2] == "cache":
            cached += 1
        else:
            executed += 1
    return executed, cached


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


def result_file_name(index, label):
    """The name `collect_mode` gives the results file of the `index`-th label."""
    return "%03d-%s.jsonl" % (index, re.sub(r"[^A-Za-z0-9_.-]", "_", label))


def collect_mode(tree, mode, labels, report_path, out_dir):
    """Findings for one mode; copies each target's results file into `out_dir`."""
    results = read_report(report_path, tree)
    found = []
    os.makedirs(out_dir)
    for index, label in enumerate(labels):
        entry = (results or {}).get(label)
        if entry is None or entry.get("success") != "SUCCESS":
            found.append(finding("build-failed", mode=mode, target=label))
            continue
        source = output_path(tree, label, entry)
        if source is None:
            found.append(finding("missing-output", mode=mode, target=label))
            continue
        name = result_file_name(index, label)
        with open(os.path.join(out_dir, name), "xb") as handle:
            handle.write(jsonio.read_bytes(source))
    return found


def build_mode(run, uncached, mode, labels):
    """Build all labels in one mode. Returns (findings, metadata)."""
    report = run.report_path(mode)
    if os.path.lexists(report):
        os.unlink(report)
    # --uncached: no remote action-cache lookups or writes, so every action runs on a worker.
    flags = ["--no-remote-cache"] if uncached else []
    code, _, err = run_buck(run.tree, ["build", "--target-platforms", "toolchains//:linux_" + mode,
                                       "--keep-going", "--build-report", report] + flags + labels)
    executed, cached = action_counts(run.tree)
    metadata = {"executed_actions": executed, "cached_actions": cached, "exit_code": code}
    out_dir = os.path.join(run.test_results, mode)
    found = collect_mode(run.tree, mode, labels, report, out_dir)
    if code != 0 and not found:
        found.append(finding("build-failed", mode=mode, target="*"))
    if code != 0:
        metadata["stderr_tail"] = err[-_TAIL_CHARS:]
    if not found:
        run.built[mode] = out_dir
    return found, metadata


def build_tree(run, uncached):
    """The build of every results target of `run.tree` in both modes; always a GateResult."""
    code, labels, err = result_targets(run.tree)
    if code != 0:
        return GateResult("build", [finding("query-failed")], {"stderr_tail": err[-_TAIL_CHARS:]})
    if not labels:
        return GateResult("build", [finding("no-results-targets")], {})
    found, metadata = [], {"targets": labels}
    for mode in grade_context.MODES:
        mode_found, mode_metadata = build_mode(run, uncached, mode, labels)
        found.extend(mode_found)
        metadata[mode] = mode_metadata
    for counter in ("executed_actions", "cached_actions"):
        metadata[counter] = sum(metadata[m][counter] for m in grade_context.MODES)
    return GateResult("build", found, metadata)


def build_gate(g):
    if g.status.get("assemble") != "PASS":
        return None  # no trustworthy tree to build
    return build_tree(head_run(g), g.args.uncached)
