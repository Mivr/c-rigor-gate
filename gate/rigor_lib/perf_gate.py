"""The `perf` step of `rigor grade` (T090, G30): the cost counts of every `c_perf` target the policy declares a
complexity class for, judged by `perf_targets_judge` (#359).

What is judged is gate-owned: the targets, their drivers and their classes come from `products/<p>/policy.toml`
(`[module."//x:y".perf.<name>]`) and from the perf bundle (`--perf DIR`), see `perf_policy`; never from the product.
The step writes the package `gate-perf/` (`perf_package`) into the grading tree, builds the `<name>_perf` targets in the
release platform (cached like any build; `--uncached` applies), reads each `perf.jsonl` and removes the package again.
Findings:

    perf-class-exceeded       a counter at n2 is above what the class allows (target, class, counter, n1, n2; the counts and the ratio are metadata)
    perf-counter-unavailable  the counter could not be read on the worker: no verdict without counts, so an error
    perf-record-bad           a record whose status is not ok (gen-overflow, run-error, crash, timeout), or too few
    perf-build-failed         the target did not build

A product without perf entries passes with info `no-perf-targets`. In role test-author the head is the stub commit:
PASS with info `not-applicable`. NOT_RUN unless the tree built and every test passed.
"""

import os

from rigor_lib import cells, grade_build, grade_context, grade_judge, grade_mutants, grade_policy, jsonio
from rigor_lib import perf_package, perf_policy, perf_targets_judge, role_judge

GATE_ID = "perf"
REQUIRED = ("assemble", "buckfiles", "build", "tests-release", "tests-san")
PLATFORM = "toolchains//:linux_release"
_TAIL_CHARS = 4000


judge_target = perf_targets_judge.judge_target
evidence = perf_targets_judge.evidence


def _inputs(g, plan=None, results=None):
    """The judge's manifest roles (perf_targets_judge.ROLES)."""
    return {"task": g.args.task, "policy": grade_policy.policy_path(g), "perf": grade_judge.perf_snapshot(g),
            "plan": None if plan is None else grade_judge.write_plan(g, GATE_ID, "plan", plan), "results": results}


def perf_gate(g):
    if g.status.get("assemble") != "PASS":
        return None
    targets = perf_policy.load(grade_policy.policy_path(g), g.perf)
    if not targets or role_judge.is_test_author(g.args.task):
        return grade_judge.run(g, perf_targets_judge, _inputs(g))   # no-perf-targets, or not-applicable
    if any(g.status.get(gate) != "PASS" for gate in REQUIRED):
        return None
    try:
        return _run(g, targets)
    finally:
        perf_package.remove(grade_context.product_dir(g.tree))
        grade_mutants.remove_shared_package_file(grade_context.product_dir(g.tree))


def _run(g, targets):
    grade_mutants.write_shared_package_file(grade_context.product_dir(g.tree))
    perf_package.write(grade_context.product_dir(g.tree), targets)
    labels = sorted({t.label for t in targets})
    report = os.path.join(g.work, "build-report-perf.json")
    if os.path.lexists(report):
        os.unlink(report)
    flags = ["--no-remote-cache"] if g.args.uncached else []
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", PLATFORM, "--keep-going",
                                                 "--build-report", report] + flags + labels)
    executed, cached = grade_build.action_counts(g.tree)
    driver = {"executed_actions": executed, "cached_actions": cached, "exit_code": code}
    if code != 0:
        driver["stderr_tail"] = err[-_TAIL_CHARS:]
    results = grade_build.read_report(report, g.tree) or {}
    directory = os.path.join(g.work, grade_context.PERF_RECORDS_DIR)
    os.makedirs(directory)
    outputs = {}
    for index, label in enumerate(labels):
        entry = results.get(cells.DISPLAY + label)
        path = grade_build.output_path(g.tree, label, entry) if entry and entry.get("success") == "SUCCESS" else None
        outputs[label] = None if path is None else "%03d.jsonl" % index
        if path is not None:
            with open(os.path.join(directory, outputs[label]), "xb") as handle:
                handle.write(jsonio.read_bytes(path))
    return grade_judge.run(g, perf_targets_judge, _inputs(g, {"outputs": outputs}, directory), driver)
