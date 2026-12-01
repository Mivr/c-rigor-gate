"""The gates `tests-msan` and `tests-tsan` of `rigor grade` (T138; P003 7.1), and what they and `mode-divergence` read
from the product's targets.

Both judge the results of their mode with the `tests` rules of `tests-release` and `tests-san` (`tests_gate`: expected
ids, fail-closed results, assertion counts), in role test-author with the same `presence_only`. Unlike those two they
build their own results: the `build` gate builds release and san for every `<name>_results`, and a target that does not
exist in a mode cannot be named in a build of it (Buck2 refuses an incompatible target named by label). So each gate
builds the subset of targets its mode has, in one Buck2 invocation of the head tree, and is NOT_RUN under the same
conditions as `tests-san` (no clean results of the build gate; this one also needs release, whose results say which test
ids each target holds).

  * `tests-msan` expects every expected id except those of a test whose link closure has a sysroot library beyond libc
    and pthread (rules/c.bzl: no msan results target). Each such test is the info `msan-not-applicable`, naming the library.
  * `tests-tsan` expects exactly the ids of the tests declared `threads = True` (the `threads` attribute of the
    `ctest_results` target); none declared is a PASS with the info `no-threaded-tests`.
  * Results of a mode that end with the sanitizer runtime's own start-up CHECK (the farm refuses
    `personality(ADDR_NO_RANDOMIZE)`, docs/toolchain.md) are the error `sanitizer-startup`, not a list of missing tests.
    There is no retry.
"""

import os
import re

from rigor_lib import cells, grade_build, grade_judge, grade_steps, jsonio, sanitizer_tests_judge
from rigor_lib.errors import InternalError

SANITIZER_MODES = ("msan", "tsan")
FACTS_RULE = "c_facts"
# The runtime's own words when it cannot re-exec itself (the `startup_diag` of selftest/sanmodes.sh).
STARTUP = re.compile(r"personality\(.*\) *!= *\(?\(?-1|memory layout is incompatible")
PREREQUISITE = sanitizer_tests_judge.PREREQUISITE
RESULTS_ATTRIBUTES = "^(test|threads)$"
BLOCKER_ATTRIBUTES = "^(facts_deps|system_libs|facts_name)$"
_ROOT = cells.DISPLAY + "//"


def _query(tree, expression, attributes):
    code, out, err = grade_build.run_buck(tree, ["uquery", expression, "--output-format", "json",
                                                 "--output-attribute", attributes])
    if code != 0:
        raise InternalError("buck2 uquery failed: %s" % err.strip()[-500:])
    return checked(jsonio.strict_loads(out.encode("utf-8")))


def checked(document):
    """A query's JSON output ({label: {attribute: value}}); anything else is an internal error."""
    if not isinstance(document, dict) or not all(isinstance(v, dict) for v in document.values()):
        raise InternalError("odd query output from buck2")
    return document


def _module(label):
    """`root//pkg:name` -> `//pkg:name` (how the facts files name a target)."""
    if not isinstance(label, str) or not label.startswith(_ROOT):
        raise InternalError("odd target label from buck2: %r" % (label,))
    return "//" + label[len(_ROOT):]


def facts_module(label):
    """`root//pkg:name_facts` -> `//pkg:name`: the one form `msan_blockers` keys by (and `_scope` looks up)."""
    module = _module(label)
    if not module.endswith("_facts"):
        raise InternalError("odd c_facts label from buck2: %r" % (label,))
    return module[:-len("_facts")]


def results_attributes(tree):
    """{`ctest_results` label: (the module of its test, whether the test declares `threads = True`)}."""
    return results_attributes_from(_query(tree, "kind(%s, //...)" % grade_build.RESULT_KIND, RESULTS_ATTRIBUTES))


def results_attributes_from(document):
    """`results_attributes` of the query's output."""
    found = {}
    for label, entry in checked(document).items():
        threads = entry.get("threads", False)
        if type(threads) is not bool:
            raise InternalError("%s: odd threads from buck2: %r" % (label, threads))
        found[label] = (_module(entry.get("test")), threads)
    return found


def declared_threads(tree):
    """{module of a `c_test`: its `threads` declaration}."""
    return dict(results_attributes(tree).values())


def declared_threads_from(document):
    """`declared_threads` of the query's output."""
    return dict(results_attributes_from(document).values())


def msan_blockers(tree):
    """{module: the first sysroot library beyond pthread in its link closure, or None} for every module with facts.

    The closure follows `facts_deps` (a library's `exported_deps` are in them), iteratively; the msan mode has no
    target for such a module (rules/c.bzl `_NOT_IN_MSAN`) or for anything that depends on it."""
    return msan_blockers_from(_query(tree, "kind(%s, //...)" % FACTS_RULE, BLOCKER_ATTRIBUTES))


def msan_blockers_from(document):
    """`msan_blockers` of the query's output."""
    own, edges = {}, {}
    for label, entry in checked(document).items():
        module = "//%s:%s" % (_module(label)[2:].partition(":")[0], entry.get("facts_name"))
        own[module] = {lib for lib in entry.get("system_libs", []) if lib != "pthread"}
        edges[module] = [_module(dep) for dep in entry.get("facts_deps", []) if dep.startswith(_ROOT)]
    blockers = {}
    for module in sorted(own):
        libs, seen, todo = set(), set(), [module]
        while todo:
            current = todo.pop()
            if current in seen or current not in own:
                continue
            seen.add(current)
            libs |= own[current]
            todo.extend(edges[current])
        blockers[module] = sorted(libs)[0] if libs else None
    return blockers


def _build(g, mode, labels):
    """(the mode's build entry for sanitizer_tests_judge, the driver's metadata) of one Buck2 build of `labels`."""
    report = os.path.join(g.work, "build-report-%s.json" % mode)
    if os.path.lexists(report):
        os.unlink(report)
    flags = ["--no-remote-cache"] if g.args.uncached else []
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", "toolchains//:linux_" + mode,
                                                 "--keep-going", "--build-report", report] + flags + labels)
    executed, cached = grade_build.action_counts(g.tree)
    driver = {"executed_actions": executed, "cached_actions": cached}
    if code != 0 and STARTUP.search(err):
        return {"exit_code": code, "startup": True, "outcomes": []}, driver
    directory = os.path.join(g.test_results, mode)
    return {"exit_code": code, "startup": False,
            "outcomes": grade_build.collect_outcomes(g.tree, labels, report, directory)}, driver


def _plan(g, mode, release_dir):
    """The planner of `tests-<mode>`: what Buck2 says of the results targets, and the build of the mode's subset."""
    attributes = results_attributes(g.tree)
    blockers = msan_blockers(g.tree) if mode == "msan" else {}
    chosen, _ = sanitizer_tests_judge.scope(mode, sorted(attributes), attributes, blockers)
    plan = {"attributes": attributes, "blockers": blockers, "build": None}
    driver = None
    if chosen:
        grade_steps._expected_input(g)   # a missing list is exit 2 before the build, as it always was
        plan["build"], driver = _build(g, mode, chosen)
    gate_id = "tests-" + mode
    return grade_judge.run(g, sanitizer_tests_judge, {
        "task": g.args.task, "plan": grade_judge.write_plan(g, gate_id, "plan", plan), "release": release_dir,
        "results": os.path.join(g.test_results, mode), "expected": grade_steps._product_input(g, grade_steps.EXPECTED_NAME),
        "approvals": g.approvals_resolved}, driver, gate=gate_id)


def sanitizer_tests_gate(mode):
    """The gate `tests-<mode>` for `msan` or `tsan` (module docstring)."""
    if mode not in SANITIZER_MODES:
        raise InternalError("no such sanitizer mode: %s" % mode)

    def gate(g):
        release, san = g.built.get("release"), g.built.get("san")
        if release is None or san is None:
            return None  # the build did not produce clean results (tests-san's condition; release names the ids)
        return _plan(g, mode, release)
    return gate
