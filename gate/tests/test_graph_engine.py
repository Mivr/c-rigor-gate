"""The graph engine of `rigor grade` (#364; docs/grade.md "Engines").

What runs Buck2 (stages Q, E1 and J1) is proven by the canary pack and `selftest/grade.sh` with `--engine graph`, and
compared with the in-process engine by `tools/engine_compare.py`. Here, without Buck2:

* stage Q: the one query's answer to each planner's query is the one Buck2 gives it (patterns, attributes);
* stage E1: what each in-process build would have reported (entries, exit code, failures, action counts);
* stage J1: every recorded judgement (`fixtures/judges/`) laid out as `rigor_judge` lays it out and judged by the
  rule's own entry over the judge's closure alone gives the recorded bytes; the judgement document and its outcomes;
  the closure and the third-party lists of every judge.
"""

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import facts_third_party, grade_build, grade_packages, graph_evidence, graph_judges, graph_layout
from rigor_lib import baselines, grade, grade_pipeline, grade_steps, grade_structure, graph_engine, graph_later, graph_plan
from rigor_lib import jsonio, judge_cmd, judge_io
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_graph_later import HEAD_DRIVER
from tests.test_judges import cases, closure_of, pydeps

ROOT = GATE_DIR.parent
RULE = (ROOT / "rules" / "grade_graph.bzl").read_text(encoding="utf-8")


def rule_entry():
    """The program `rigor_judge` runs (`_ENTRY` of rules/grade_graph.bzl), as Python text."""
    block = RULE.split("_ENTRY = \"\\n\".join([", 1)[1].split("\n])", 1)[0]
    return "\n".join(json.loads(line.strip().rstrip(",")) for line in block.strip().splitlines())


def rule_interpreter():
    """The interpreter and its flags in the command of `rigor_judge` (rules/grade_graph.bzl), up to `_ENTRY`."""
    block = RULE.split("ctx.actions.run(\n        cmd_args(\n", 1)[1].split("            _ENTRY,", 1)[0]
    return [json.loads(line.strip().rstrip(",")) for line in block.strip().splitlines()]


def layout_of(targets):
    return graph_layout.Layout(targets)


LAYOUT = {
    "root//core:core_facts": {"buck.type": "c_facts", "kind": "c_library", "facts_name": "core", "srcs": ["root//core/core.c"],
                              "facts_deps": [], "unit": "root//core:core", "system_libs": []},
    "root//core:core_facts_san": {"buck.type": "c_san_facts", "kind": "c_library", "facts_name": "core"},
    "root//core:core_facts_msan": {"buck.type": "c_msan_facts", "kind": "c_library", "facts_name": "core"},
    "root//core:core_mutsrc": {"buck.type": "mutsrc", "headers": ["root//core/core.h"]},
    "root//core:core_test_results": {"buck.type": "ctest_results", "test": "root//core:core_test", "threads": False},
    "root//app:app_facts": {"buck.type": "c_android_facts", "kind": "c_android_so", "facts_name": "app"},
    "root//app:app": {"buck.type": "android_so"},
    "root//app:shop_check": {"buck.type": "apk_check"},
    "root//app:shop_check_extra": {"buck.type": "apk_checker"},
}


class StageQ(TempDirTestCase):
    def test_each_planner_query_is_answered_as_buck2_answers_it(self):
        layout = layout_of(LAYOUT)
        self.assertEqual(layout.labels(graph_layout.FACTS), ["root//core:core_facts"])
        self.assertEqual(layout.labels(graph_layout.ANDROID_FACTS), ["root//app:app_facts"])
        self.assertEqual(layout.labels(graph_layout.ANDROID_SO), ["root//app:app"])
        self.assertEqual(layout.labels(graph_layout.APK_CHECK), ["root//app:shop_check"])   # anchored: not apk_checker
        self.assertEqual(layout.labels(graph_layout.STRUCTURE_FACTS), ["root//app:app_facts", "root//core:core_facts"])
        self.assertEqual(layout.labels("c_san_facts"), ["root//core:core_facts_san"])
        self.assertEqual(layout.attributes(graph_layout.RESULTS, graph_layout.RESULTS_ATTRIBUTES),
                         {"root//core:core_test_results": {"test": "root//core:core_test", "threads": False}})
        self.assertEqual(layout.attributes(graph_layout.MUTSRC, graph_layout.HEADERS),
                         {"root//core:core_mutsrc": {"headers": ["root//core/core.h"]}})
        self.assertEqual(layout.attributes(graph_layout.FACTS, graph_layout.BLOCKER_ATTRIBUTES)["root//core:core_facts"],
                         {"facts_deps": [], "facts_name": "core", "system_libs": []})

    def test_the_one_query_asks_every_pattern_and_attribute_of_the_planners(self):
        expression = graph_layout.union_expression()
        for pattern in graph_layout.PATTERNS:
            self.assertIn("(?:%s)" % pattern.strip("'\""), expression)
        names = set()
        for regex in graph_layout.ATTRIBUTES:
            names |= {name for name in graph_layout.NAMES if re.search(regex, name)}
        self.assertEqual(names, set(graph_layout.NAMES))
        selected = re.compile(graph_layout.union_attributes())
        self.assertTrue(all(selected.search(name) for name in graph_layout.NAMES + (graph_layout.TYPE,)))
        self.assertFalse(selected.search("visibility"))

    def test_the_patterns_are_the_planners_own(self):
        from rigor_lib import grade_checks, grade_sanmodes, grade_structure
        self.assertEqual(graph_layout.FACTS, grade_checks.FACTS_KIND)
        self.assertEqual(graph_layout.ANDROID_FACTS, grade_checks.ANDROID_FACTS_KIND)
        self.assertEqual(graph_layout.ANDROID_SO, grade_checks.ANDROID_SO_KIND)
        self.assertEqual(graph_layout.APK_CHECK, "'^%s$'" % grade_checks.ANDROID_APK_CHECK_KIND)
        self.assertEqual(graph_layout.RESULTS, grade_build.RESULT_KIND)
        self.assertEqual(graph_layout.STRUCTURE_FACTS, grade_structure.STRUCTURE_FACTS_RULE)
        self.assertEqual(graph_layout.TWINS, tuple(rule for _, rule in grade_structure.MODE_RULES))
        self.assertEqual(graph_layout.RESULTS_ATTRIBUTES, grade_sanmodes.RESULTS_ATTRIBUTES)
        self.assertEqual(graph_layout.BLOCKER_ATTRIBUTES, grade_sanmodes.BLOCKER_ATTRIBUTES)

    def test_a_failed_query_fails_every_planner_that_asks(self):
        layout = graph_layout.Layout({}, "boom\n")
        with self.assertRaisesRegex(InternalError, "buck2 uquery failed: boom"):
            layout.labels(graph_layout.FACTS)

    def test_odd_output_is_refused(self):
        for text in ('[]', '{"root//a:b": {"kind": "x"}}', '{"root//a:b": 1}'):
            with self.subTest(text=text), self.assertRaises(InternalError):
                graph_layout.parse(text)


def stage(report, code=0, stderr="", counts=None, strings=None):
    """A graph_evidence.Stage whose E1 already ran with this outcome."""
    done = graph_evidence.Stage("/tree", "/work", False)
    done.code, done.stderr, done.report, done.strings, done.counts = code, stderr, report, strings or {}, counts or {}
    done.requested = lambda request, label: (label if request.platform == graph_evidence.RELEASE
                                             else "project//grade/x/gate-evidence:" + graph_evidence.wrapper_name(
                                                 request.platform, graph_evidence.base(label))
                                             + label[len(graph_evidence.base(label)):])
    return done


class StageE1(TempDirTestCase):
    def test_each_request_gets_what_its_own_build_would_report(self):
        wrapped = "project//grade/x/gate-evidence:" + graph_evidence.wrapper_name("linux_san", "root//a:a_facts_san")
        report = {"root//a:a_facts": {"success": "SUCCESS", "outputs": {"DEFAULT": ["o1"], "calls": ["c1"]}},
                  wrapped: {"success": "SUCCESS", "outputs": {"DEFAULT": ["o2"], "calls": ["c2"]}}}
        done = stage(report, counts={("root//a:a_facts", "linux_release"): (2, 3), ("root//a:a_facts_san", "linux_san"):
                                     (1, 0), ("root//a:a_facts", "linux_san"): (9, 9)})
        release = done.answer(graph_evidence.Request("linux_release", ("root//a:a_facts", "root//a:a_facts[calls]")))
        self.assertEqual(release.results, {"root//a:a_facts": report["root//a:a_facts"]})
        self.assertEqual((release.exit_code, release.executed, release.cached), (0, 2, 3))
        san = done.answer(graph_evidence.Request("linux_san", ("root//a:a_facts_san", "root//a:a_facts_san[calls]")))
        self.assertEqual(san.results, {"root//a:a_facts_san": report[wrapped]})
        self.assertEqual((san.exit_code, san.executed, san.cached), (0, 1, 0))

    def test_a_request_fails_with_e1_only_where_one_of_its_targets_failed(self):
        report = {"root//a:ok": {"success": "SUCCESS", "outputs": {"DEFAULT": ["o"]}},
                  "root//a:bad": {"success": "FAIL", "outputs": {}, "configured": {"cfg": {"errors": [
                      {"message_content": "7"}]}}}}
        done = stage(report, code=3, stderr="tail", strings={"7": "Action failed\nStderr:\npersonality(0x0) != -1\n"})
        good = done.answer(graph_evidence.Request("linux_release", ("root//a:ok",)))
        self.assertEqual((good.exit_code, good.failures), (0, ""))
        bad = done.answer(graph_evidence.Request("linux_release", ("root//a:ok", "root//a:bad")))
        self.assertEqual(bad.exit_code, 3)
        self.assertIn("personality(0x0) != -1", bad.failures)
        self.assertEqual(bad.stderr, "tail")
        missing = stage({}, code=0).answer(graph_evidence.Request("linux_release", ("root//a:gone",)))
        self.assertEqual(missing.exit_code, graph_evidence.BUILD_FAILED)

    def test_actions_are_counted_for_their_owner_in_its_mode(self):
        lines = [("root//a:a_facts (toolchains//:linux_release#e2375fbe4e23c7fb) (cscan a.c)", "cache"),
                 ("root//a:a_facts (toolchains//:linux_release#e2375fbe4e23c7fb) (calls a.c)", "re(OSFamily=linux)"),
                 ("root//a:a_facts_san (toolchains//:linux_san#fd21e9c1438ff605) (cscan a.c)", "re(x)"),
                 ("toolchains//:llvm (toolchains//:platforms#aefbe49061e5d332) (fetched_tree llvm)", "cache"),
                 ("prelude//x:y (prelude//platforms:default#0123abcd) (copy y)", "cache"),
                 ("odd line", "cache")]
        self.assertEqual(graph_evidence.owner_counts(lines), {
            ("root//a:a_facts", "linux_release"): (1, 1), ("root//a:a_facts_san", "linux_san"): (1, 0),
            ("toolchains//:llvm", "platforms"): (0, 1)})

    def test_the_evidence_package_names_each_target_in_its_mode_once(self):
        text = graph_evidence.package_text({("linux_san", "root//a:a_facts_san"), ("linux_msan", "root//a:a_results")},
                                           "cn_x")
        self.assertTrue(text.startswith(graph_evidence.LOAD_LINE))
        self.assertIn('platform = "linux_san", actual = "cn_x//a:a_facts_san")', text)
        self.assertIn('platform = "linux_msan", actual = "cn_x//a:a_results")', text)
        self.assertNotEqual(graph_evidence.wrapper_name("linux_san", "root//a:b"),
                            graph_evidence.wrapper_name("linux_msan", "root//a:b"))
        self.assertEqual(graph_evidence.platform_of("toolchains//:linux_tsan"), "linux_tsan")
        with self.assertRaises(InternalError):
            graph_evidence.platform_of("toolchains//:wasm32_release")
        self.assertIn("gate-evidence", grade_packages.PACKAGES)
        self.assertIn("gate-judges", grade_packages.PACKAGES)
        for platform in graph_evidence.PLATFORMS[1:]:
            self.assertIn('"%s": _evidence_' % platform, RULE)


class Phases(TempDirTestCase):
    def test_the_product_is_built_before_gate_structure_is_written(self):
        order = []
        release = graph_evidence.RELEASE

        def request(plan):
            plan.requests.update({
                "facts": graph_evidence.Request(release, ("root//a:a_facts",)),
                "build-release": graph_evidence.Request(release, ("root//a:a_results",)),
                "build-san": graph_evidence.Request("linux_san", ("root//a:a_results",)),
                "structure": graph_evidence.Request(release, ("project//grade/x/gate-structure:s_a",)),
                "tests-msan": graph_evidence.Request("linux_msan", ("root//a:a_results",))})
            plan.notes["structure"] = (["//a:a"], {}, ["project//grade/x/gate-structure:s_a"])

        def build(stage, requests, extra=()):
            order.append(sorted(label for r in requests for label in r.labels))
            stage.code, stage.report, stage.counts = 0, {}, {}

        g = SimpleNamespace(status={"assemble": "PASS", "toolchain": "PASS"}, tree="/tree", work="/work",
                            args=SimpleNamespace(uncached=False))
        with mock.patch.object(graph_layout, "query", return_value=layout_of({})), \
                mock.patch.object(graph_plan.Plan, "request", request), \
                mock.patch.object(graph_evidence.Stage, "build", build), \
                mock.patch.object(grade_structure, "write_package", lambda tree, modules: order.append("gate-structure")), \
                mock.patch.object(graph_plan.Plan, "collect_first", lambda plan, stage: setattr(plan, "e1", stage)), \
                mock.patch.object(graph_plan.Plan, "collect_second", lambda plan, stage: None), \
                mock.patch.object(graph_later, "config_flags", return_value=[]), \
                mock.patch.object(graph_evidence, "grade_context", SimpleNamespace(tree_cell=lambda tree: "x")), \
                mock.patch.object(grade_packages, "write", lambda tree, package, files: order.append(package)), \
                mock.patch.object(graph_later.Later, "write_perf"), \
                mock.patch.object(graph_judges.Judges, "add", return_value=[]), \
                mock.patch.object(graph_judges.Judges, "read", return_value={}):
            stages = graph_engine.Stages(g)
        self.assertEqual(order, ["gate-evidence", ["root//a:a_facts", "root//a:a_results", "root//a:a_results"],
                                 "gate-structure",
                                 ["project//grade/x/gate-structure:s_a", "root//a:a_results"]])
        e1 = stages.plan.e1
        self.assertEqual(e1.answer(stages.plan.requests["structure"]).exit_code, graph_evidence.BUILD_FAILED)
        with self.assertRaises(InternalError):
            e1.answer(graph_evidence.Request(release, ("root//a:a_facts",)))

    def test_gate_evidence_is_written_once_for_both_builds(self):
        written, commands = [], []
        first = graph_evidence.Request("linux_san", ("root//a:a_results",))
        second = graph_evidence.Request("linux_msan", ("root//a:a_facts_msan", "root//a:a_facts_msan[calls]"))
        empty = graph_evidence.Request("linux_tsan", ())

        def run_buck(tree, argv, compiles=False):
            commands.append(argv)
            return 0, "", ""

        with mock.patch.object(grade_packages, "write", lambda tree, package, files: written.append((package, files))), \
                mock.patch.object(grade_build, "run_buck", run_buck), \
                mock.patch.object(graph_evidence.graph_events, "what_ran", return_value=[]), \
                mock.patch.object(graph_evidence, "read_report", return_value=({}, {})), \
                mock.patch.object(graph_evidence, "grade_context", SimpleNamespace(tree_cell=lambda tree: "cn_x")), \
                mock.patch.object(grade_packages, "label", lambda label, tree: "project//grade/cn_x" + label[1:]):
            e1 = graph_evidence.Builds("/tree", "/work", False, [first, second, empty])
            e1.build([first])
            e1.build([second, empty])
        self.assertEqual([package for package, _ in written], ["gate-evidence"])
        text = written[0][1][0][1].decode()
        self.assertIn('platform = "linux_san", actual = "cn_x//a:a_results")', text)
        self.assertIn('platform = "linux_msan", actual = "cn_x//a:a_facts_msan")', text)
        self.assertEqual([argv[0] for argv in commands], ["build", "build"])
        self.assertTrue(commands[0][-1].endswith(graph_evidence.wrapper_name("linux_san", "root//a:a_results")))
        self.assertIn("/work/build-report-e1-2.json", commands[1])
        self.assertEqual(e1.answer(empty).exit_code, 0)

    def test_a_failed_write_of_gate_structure_is_structure_s_error(self):
        plan = graph_plan.Plan(SimpleNamespace(tree="/tree"), layout_of({}))
        plan.requests["structure"] = graph_evidence.Request(graph_evidence.RELEASE, ("x",))
        plan.notes["structure"] = (["//a:a"], {}, ["x"])
        with mock.patch.object(grade_structure, "write_package", side_effect=InternalError("disk")):
            plan.write_structure()
        self.assertEqual(str(plan.errors["structure"]), "disk")
        self.assertEqual(plan.phases(), ([], []))


class Driver(TempDirTestCase):
    def test_the_driver_s_results_are_baselined_once_by_the_pipeline(self):
        applied = []
        made = {gate: GateResult(gate, [], {}) for gate in ("clone", "contract", "assemble")}

        def step(gate):
            def run(g):
                if gate == "toolchain":
                    raise InternalError("no toolchain")
                return made[gate]
            return run
        gates = [(gate, step(gate)) for gate, _ in grade_pipeline.GATES]
        g = SimpleNamespace(status={}, results=str(self.tmp), selected={"clone", "contract", "assemble", "toolchain"})
        with mock.patch.object(grade_pipeline, "GATES", gates), mock.patch.object(grade, "grade_pipeline") as pipeline, \
                mock.patch.object(grade_steps, "check_witness_inputs"), \
                mock.patch.object(baselines, "apply", lambda g, result: applied.append(result) or result):
            pipeline.GATES = gates
            replayed = graph_engine.steps(g)
            self.assertEqual(applied, [])
            self.assertEqual(g.status, {"clone": "PASS", "assemble": "PASS"})
            stopped = grade.run_gates(g, replayed)
        self.assertEqual(str(stopped), "no toolchain")
        self.assertEqual(applied, [made["clone"], made["contract"], made["assemble"]])
        self.assertFalse(set(graph_engine.DRIVER) & set(baselines.CHECKS))


class Judgement(TempDirTestCase):
    def args(self, gate, files, roles, out, outputs=(), empty=()):
        """The arguments `rigor_judge` gives `judge_io.action` over `files` ({path: bytes}) laid out for `roles`."""
        blobs = self.tmp / "blobs"
        blobs.mkdir(exist_ok=True)
        digests = {}
        for path, data in files.items():
            digests[path] = jsonio.sha256_hex(data)
            (blobs / digests[path]).write_bytes(data)
        self.made = getattr(self, "made", 0) + 1
        layout = self.tmp / ("layout-%d.json" % self.made)
        layout.write_bytes(judge_io.layout_bytes(gate, roles, digests, empty, None))
        return (["--layout", str(layout), "--blobs", str(blobs), "--root", str(self.tmp / ("in-%d" % self.made)),
                 "--out", out] + [item for name, path in outputs for item in ("--output", "%s=%s" % (name, path))])

    def test_every_outcome_is_a_document_and_the_action_succeeds(self):
        build = judge_cmd.BY_GATE["build"]
        status = jsonio.canonical_dumps({"query": "failed", "targets": [], "modes": {}})
        roles = {"status": "status/status.json"}
        out = str(self.tmp / "j.json")
        self.assertEqual(judge_io.action(build, self.args("build", {"status/status.json": status}, roles, out)), 0)
        result, error = judge_io.read_judgement(Path(out).read_bytes(), "build")
        self.assertEqual((result.status, error), ("FAIL", None))
        self.assertEqual(result.to_json_bytes(), build.judge_status(json.loads(status)).to_json_bytes())
        judge_io.action(build, self.args("build", {"status/status.json": b"{"}, roles, out))
        result, error = judge_io.read_judgement(Path(out).read_bytes(), "build")
        self.assertIsNone(result)
        (self.tmp / "status.json").write_bytes(b"{")
        with self.assertRaises(Exception) as raised:   # what the in-process grade records for the same input
            judge_io.judge(build, judge_io.parse_manifest(judge_io.manifest_bytes(
                "build", {"status": str(self.tmp / "status.json")})))
        self.assertEqual(error, judge_io.error_text(raised.exception))

    def test_the_action_makes_its_input_directory_from_the_layout_alone(self):
        names = {"tree/core/notes-\u00fc-\U0001f600.txt": b"a", "tree/core/back\\slash.txt": b"b",
                 "tree/core/x.c": b"a"}
        seen = {}

        def judge(manifest):
            root = manifest.path("tree")
            seen.update({os.path.relpath(os.path.join(d, f), root): Path(d, f).read_bytes()
                         for d, _, fs in os.walk(root) for f in fs})
            seen["empty"] = sorted(os.listdir(os.path.join(root, "e")))
            return GateResult("fake", [], {})
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={"tree": judge_io.REQUIRED},
                                 judge=judge)
        out = str(self.tmp / "j.json")
        args = self.args("fake", names, {"tree": "tree"}, out, empty=["tree/e"])
        judge_io.action(module, args)
        self.assertEqual(judge_io.read_judgement(Path(out).read_bytes(), "fake")[0].status, "PASS")
        self.assertEqual(seen, {**{k[len("tree/"):]: v for k, v in names.items()}, "empty": []})
        root = Path(args[args.index("--root") + 1])
        self.assertEqual(list(root.iterdir()), [])   # a declared output: no product name is left in it

    def test_a_layout_that_cannot_be_made_fails_the_action(self):
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={}, judge=lambda m: None)
        args = self.args("fake", {"a/x": b"x"}, {}, str(self.tmp / "j.json"))
        (self.tmp / "blobs" / jsonio.sha256_hex(b"x")).write_bytes(b"y")
        with self.assertRaises(InternalError):
            judge_io.action(module, args)
        good = self.sub("good")
        (good / jsonio.sha256_hex(b"x")).write_bytes(b"x")
        judge_io.lay_out(judge_io.layout_bytes("fake", {}, {"a/x": jsonio.sha256_hex(b"x")}, [], None), str(good), None,
                         str(self.tmp / "fine"))
        self.assertEqual((self.tmp / "fine" / "a" / "x").read_bytes(), b"x")
        for index, path in enumerate(("../x", "/x", "a//x", "a/./x", "")):
            layout = judge_io.layout_bytes("fake", {}, {path: jsonio.sha256_hex(b"x")}, [], None)
            with self.subTest(path=path), self.assertRaises(InternalError):
                judge_io.lay_out(layout, str(good), None, str(self.tmp / ("r%d" % index) / "in"))
        for index, path in enumerate(("../e", "/e", "")):
            with self.subTest(empty=path), self.assertRaises(InternalError):
                judge_io.lay_out(judge_io.layout_bytes("fake", {}, {}, [path], None), str(good), None,
                                 str(self.tmp / ("e%d" % index) / "in"))
        with self.assertRaises(InternalError):
            judge_io.lay_out(judge_io.layout_bytes("fake", {}, {"a": "../../etc/passwd"}, [], None), "/", None,
                             str(self.tmp / "r"))

    def test_an_error_reads_as_the_in_process_grade_writes_it(self):
        exc = InternalError("x: y")
        self.assertEqual(judge_io.error_text(exc), "InternalError: x: y")
        self.assertEqual(judge_io.failed("g", exc).metadata, {"error": judge_io.error_text(exc)})

    def test_not_run_and_declared_outputs(self):
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={}, OUTPUTS=("table",),
                                 judge=lambda manifest: None)
        out, table = str(self.tmp / "j.json"), str(self.tmp / "t")
        judge_io.action(module, self.args("fake", {}, {}, out, [("table", table)]))
        self.assertEqual(judge_io.read_judgement(Path(out).read_bytes(), "fake"), (None, None))
        self.assertEqual(Path(table).read_bytes(), b"")
        module.judge = lambda manifest: (GateResult("fake", [], {}), {"table": b"rows"})
        judge_io.action(module, self.args("fake", {}, {}, out, [("table", table)]))
        self.assertEqual(Path(table).read_bytes(), b"rows")
        self.assertEqual(judge_io.read_judgement(Path(out).read_bytes(), "fake")[0].status, "PASS")

    def test_a_memory_error_fails_the_action_instead_of_being_cached(self):
        def exhausted(manifest):
            raise MemoryError()
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={}, judge=exhausted)
        with self.assertRaises(MemoryError):
            judge_io.action(module, self.args("fake", {}, {}, str(self.tmp / "j.json")))

    def test_a_malformed_judgement_is_refused(self):
        good = GateResult("build", [finding("build-failed", mode="san", target="*")], {"targets": []})
        self.assertEqual(judge_io.read_judgement(judge_io.judgement_bytes(good), "build")[0].findings, good.findings)
        document = json.loads(judge_io.judgement_bytes(good))
        for broken in ({"outcome": "result"}, {"outcome": "result", "result": dict(document["result"], gate="symbols")},
                       {"outcome": "result", "result": dict(document["result"], status="PASS")},
                       {"outcome": "not-run", "result": None}, {"outcome": "error", "error": 3}, {"outcome": "x"}):
            with self.subTest(broken=broken), self.assertRaises(InternalError):
                judge_io.read_judgement(jsonio.canonical_dumps(broken), "build")


class StageJ1(TempDirTestCase):
    """Every judgement recorded from a real grade, judged as J1's action judges it."""

    def setUp(self):
        super().setUp()
        self.library = pydeps.load_library(str(ROOT))
        self.closures = {}

    def closure(self, module):
        if module not in self.closures:
            root = self.sub("closure-" + module)
            for path in pydeps.closure_files(self.library, closure_of(self.library, module)):
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / path, target)
            self.closures[module] = root
        return self.closures[module]

    def call_of(self, package):
        """The arguments of the package's last `rigor_judge` call, as Python values."""
        call = package.calls[-1]
        values = dict(re.findall(r"^    (\w+) = (.*),$", call, re.M))
        return {key: eval(value, {"True": True, "False": False, "None": None}) for key, value in values.items()}

    def run_rule(self, package, judging, work, after=None):
        """`rigor_judge`'s action over the package's last call, as the rule runs it: its blobs by digest, its layout,
        the closure's third-party lists, the interpreter and flags of the rule, its `_ENTRY`."""
        call = self.call_of(package)
        name = judging.module.__name__.rpartition(".")[2]
        blobs = work / "blobs"
        blobs.mkdir()
        for source in call["blobs"]:
            digest = source[len(graph_judges.INPUTS) + 1:]
            (blobs / digest).write_bytes(package.blobs[digest])
        layout = work / "layout.json"
        layout.write_bytes(package.blobs[call["layout"][len(graph_judges.INPUTS) + 1:]])
        out = work / "judgement.json"
        interpreter = rule_interpreter()
        self.assertEqual(interpreter[:2], ["/usr/bin/env", "python3"])
        command = [sys.executable] + interpreter[2:] + [rule_entry(), str(self.closure(name) / "gate"),
                                                        "rigor_lib." + name, "--layout", str(layout), "--blobs", str(blobs)]
        if call["third_party"]:
            command += ["--third-party", judging.roles[graph_judges.THIRD_PARTY]]
        command += ["--root", str(work / "inputs"), "--out", str(out)]
        for output in judging.outputs:
            command += ["--output", "%s=%s" % (output, work / output)]
        for role, path in sorted((after or {}).items()):
            command += ["--after", "%s=%s" % (role, path)]
        done = subprocess.run(command, cwd=str(work), capture_output=True, text=True, timeout=300,
                              env={"PATH": "/usr/bin:/bin"})
        self.assertEqual(done.returncode, 0, done.stderr)
        return judge_io.read_judgement(out.read_bytes(), judging.gate)

    def judged(self, manifest, module, label):
        """The action's (GateResult, error, work dir) for the recorded `manifest`, laid out and judged as J1 does."""
        judging = graph_plan.Judging(manifest.gate, module, manifest.inputs, outputs=tuple(getattr(module, "OUTPUTS", ())))
        package = graph_judges.Package()
        third_party = manifest.inputs.get(graph_judges.THIRD_PARTY)
        with mock.patch.object(facts_third_party, "DEFAULT_DIR", third_party or "/nowhere"):
            package.add(judging)
        work = self.sub("case-" + label)
        result, error = self.run_rule(package, judging, work)
        return result, error, work

    def test_the_action_runs_python_isolated_without_site_or_bytecode(self):
        self.assertEqual(rule_interpreter(), ["/usr/bin/env", "python3", "-I", "-S", "-B", "-c"])

    def test_every_recorded_judgement_is_judged_alike_by_the_action(self):
        judged = set()
        for index, case in enumerate(cases()):
            module = case.module()
            name = module.__name__.rpartition(".")[2]
            self.assertIn(name, graph_judges.CLOSURES)
            judged.add(name)
            with self.subTest(case=case.name):
                result, error, work = self.judged(case.manifest(), module, str(index))
                self.assertIsNone(error)
                self.assertEqual(result.to_json_bytes().decode(), case.expected.decode())
                for output, data in case.outputs().items():
                    self.assertEqual((work / output).read_bytes(), data)
        self.assertEqual(judged, set(graph_judges.CLOSURES))

    def test_mutants_witness_reads_the_head_s_judgement_through_the_action_s_after(self):
        compared = 0
        for index, case in enumerate(cases()):
            manifest = case.manifest()
            if manifest.gate != "mutants-witness" or manifest.inputs["head"] is None:
                continue
            with self.subTest(case=case.name):
                head = json.loads(Path(manifest.inputs["head"]).read_text(encoding="utf-8"))
                metadata = {key: value for key, value in head["metadata"].items() if key not in HEAD_DRIVER}
                work = self.sub("after-%d" % index)
                (work / "head.json").write_bytes(judge_io.judgement_bytes(GateResult("mutants", head["findings"], metadata)))
                module = case.module()
                judging = graph_plan.Judging(manifest.gate, module, dict(manifest.inputs, head=None),
                                             outputs=tuple(getattr(module, "OUTPUTS", ())), after={"head": "mutants"})
                package = graph_judges.Package()
                with mock.patch.object(facts_third_party, "DEFAULT_DIR",
                                       manifest.inputs.get(graph_judges.THIRD_PARTY) or "/nowhere"):
                    package.add(judging)
                result, error = self.run_rule(package, judging, work, after={"head": work / "head.json"})
                self.assertIsNone(error)
                self.assertEqual(result.to_json_bytes(), case.expected)
                compared += 1
        self.assertGreaterEqual(compared, 2)

    def test_the_ram_budget_next_to_the_policy_is_judged_by_the_action(self):
        budgeted = 0
        for index, case in enumerate(c for c in cases() if c.gate == "symbols"):
            root = self.sub("budget-%d" % index) / "case"
            shutil.copytree(case.root, root)
            policy = root / case.manifest().inputs["policy"][len(str(case.root)) + 1:]
            (policy.parent / "ram-budget.toml").write_bytes(b'[binary."//nowhere:x"]\nmax_bytes = 0\n')
            for path in (root / "facts").glob("*.json"):
                path.write_text(path.read_text(encoding="utf-8").replace('"kind":"c_test"', '"kind":"c_binary"'),
                                encoding="utf-8")
            manifest = judge_io.parse_manifest(case.manifest_path.read_bytes(), str(root))
            with self.subTest(case=case.name):
                result, error, _ = self.judged(manifest, case.module(), "budget-%d" % index)
                self.assertIsNone(error)
                expected = case.module().judge(manifest)
                self.assertEqual(result.to_json_bytes(), expected.to_json_bytes())
                self.assertNotEqual(result.to_json_bytes(), case.expected)
                budgeted += any(f["rule"] == "ram-unbudgeted" for f in json.loads(result.to_json_bytes())["findings"])
        self.assertGreater(budgeted, 0)

    def test_j1_runs_on_a_daemon_whose_toolchain_failed_and_e1_does_not(self):
        primed, ran = [], []
        g = SimpleNamespace(tree="/tree", work=str(self.tmp), results=str(self.tmp))
        judging = graph_plan.Judging("contract", judge_cmd.BY_GATE["contract"], {})
        with mock.patch.object(grade_build, "verify_daemon", lambda tree: primed.append(tree)), \
                mock.patch.object(grade_build, "_run_buck", lambda tree, argv: ran.append(argv) or (0, "", "")), \
                mock.patch.object(grade_build.grade_context, "daemon_verified", return_value=False), \
                mock.patch.object(grade_packages, "write"), mock.patch.object(grade_build, "read_report", return_value={}), \
                mock.patch.object(graph_judges.grade_judge, "manifest_record"), \
                mock.patch.object(graph_judges.grade_context, "product_dir", return_value="/tree/product"), \
                mock.patch.object(graph_evidence, "read_report", return_value=({}, {})), \
                mock.patch.object(grade_packages, "exists", return_value=False), \
                mock.patch.object(graph_evidence.graph_events, "what_ran", return_value=[]), \
                mock.patch.object(graph_evidence.grade_context, "tree_cell", return_value="x"), \
                mock.patch.object(grade_packages, "label", lambda label, tree: "project//grade/x" + label[1:]):
            graph_judges.run(g, {"contract": judging}, True)
            self.assertEqual(primed, [])
            self.assertIn("--no-remote-cache", ran[0])
            graph_evidence.Stage("/tree", str(self.tmp), True).build([graph_evidence.Request("linux_release", ("root//a:b",))])
            self.assertEqual(primed, ["/tree"])

    def layout(self, package):
        return json.loads(package.blobs[self.call_of(package)["layout"][len(graph_judges.INPUTS) + 1:]])

    def test_a_judgement_names_no_path_of_the_grading(self):
        (self.tmp / "facts").mkdir()
        (self.tmp / "facts" / "000.json").write_bytes(b"{}")
        (self.tmp / "facts" / "empty").mkdir()
        (self.tmp / "policy.toml").write_bytes(b"x = 1\n")
        package = graph_judges.Package()
        roles = package.add(graph_plan.Judging("semantic-suppressions", judge_cmd.BY_GATE["semantic-suppressions"], {
            "facts": str(self.tmp / "facts"), "policy": str(self.tmp / "policy.toml"),
            "third_party": facts_third_party.DEFAULT_DIR}))
        self.assertEqual(roles, {"facts": "facts", "policy": "policy/policy.toml", "third_party": "third_party"})
        call = package.calls[0]
        self.assertNotIn(str(self.tmp), call)
        layout = self.layout(package)
        self.assertEqual(layout["files"], {"facts/000.json": jsonio.sha256_hex(b"{}"),
                                           "policy/policy.toml": jsonio.sha256_hex(b"x = 1\n")})
        self.assertEqual((layout["empty"], layout["third_party"], layout["roles"]), (["facts/empty"], "third_party", roles))
        self.assertNotIn(str(self.tmp), json.dumps(layout))
        self.assertIn("third_party = True", call)
        self.assertIn('closure = "gate//gate/rigor_lib:judge_semantic_suppressions"', call)
        names = [path for path, _ in package.files()]
        self.assertEqual(names[0], "BUCK")
        self.assertTrue(all(re.fullmatch(r"in/[0-9a-f]{64}", name) for name in names[1:]), names)

    def test_no_name_of_the_product_reaches_the_build_file(self):
        tree = self.tmp / "tree" / "core"
        tree.mkdir(parents=True)
        odd = ["notes-\u00fc-\U0001f600.txt", "back\\slash \"quoted\".txt", "new\nline.txt"]
        for name in odd:
            (tree / name).write_bytes(name.encode("utf-8"))
        package = graph_judges.Package()
        package.add(graph_plan.Judging("structure", judge_cmd.BY_GATE["structure"], {
            "policy": None, "plan": None, "tree": str(self.tmp / "tree"), "structure": None}))
        build = package.files()[0][1]
        self.assertTrue(build.isascii())
        self.assertTrue(re.fullmatch(rb'[ -~\n]*', build))
        for name in odd + ["notes", "slash", "line"]:
            self.assertNotIn(name.encode("utf-8"), build)
        self.assertEqual(sorted(self.layout(package)["files"]), sorted("tree/core/" + name for name in odd))
        with self.subTest("the action lays them out"):
            files = {}

            def judge(manifest):
                root = manifest.path("tree")
                files.update({os.path.relpath(os.path.join(d, f), root): Path(d, f).read_bytes()
                              for d, _, fs in os.walk(root) for f in fs})
                return None
            work = self.sub("odd")
            blobs = work / "blobs"
            blobs.mkdir()
            for digest, data in package.blobs.items():
                (blobs / digest).write_bytes(data)
            roles = dict.fromkeys(judge_cmd.BY_GATE["structure"].ROLES, judge_io.OPTIONAL)
            fake = SimpleNamespace(__name__="rigor_lib.fake", GATES=("structure",), ROLES=roles, judge=judge)
            (work / "layout.json").write_bytes(package.blobs[self.call_of(package)["layout"][3:]])
            judge_io.action(fake, ["--layout", str(work / "layout.json"), "--blobs", str(blobs), "--root",
                                   str(work / "in"), "--out", str(work / "j.json")])
            self.assertEqual(files, {"core/" + name: name.encode("utf-8") for name in odd})

    def test_the_product_directory_is_laid_out_from_the_clone_not_read_in_the_tree(self):
        product = self.tmp / "tree" / "product"
        (product / "core").mkdir(parents=True)
        (product / "core" / "a.c").write_bytes(b"in the tree")
        read = []
        package = graph_judges.Package((str(product), lambda: read.append(1) or {"core/a.c": b"from git", "b\\c.txt": b"x"}))
        with mock.patch.object(graph_judges, "_tree", side_effect=AssertionError("the tree was walked")), \
                mock.patch.object(jsonio, "read_bytes", side_effect=AssertionError("a file of the tree was read")):
            package.add(graph_plan.Judging("structure", judge_cmd.BY_GATE["structure"], {
                "policy": None, "plan": None, "tree": str(product), "structure": None}))
            package.add(graph_plan.Judging("decoupling", judge_cmd.BY_GATE["decoupling"], {"tree": str(product)}))
        self.assertEqual(read, [1])
        self.assertEqual(self.layout(package)["files"], {"tree/b\\c.txt": jsonio.sha256_hex(b"x"),
                                                        "tree/core/a.c": jsonio.sha256_hex(b"from git")})

    def test_the_product_files_are_the_clone_s_and_assemble_s(self):
        entries = [SimpleNamespace(path=b"core/a.c"), SimpleNamespace(path=b"other.c")]
        g = SimpleNamespace(tree="/t", src="/src", head="h")
        with mock.patch.object(graph_judges.grade_tree, "list_tree", return_value=entries), \
                mock.patch.object(graph_judges.grade_tree, "read_blobs", lambda src, wanted: [b"a"] * len(wanted)):
            with mock.patch.object(graph_judges.grade_context, "product_files",
                                   return_value={"core/a.c": jsonio.sha256_hex(b"a")}):
                self.assertEqual(graph_judges.product_files(g), {"core/a.c": b"a"})
            for recorded in ({"core/a.c": jsonio.sha256_hex(b"b")}, {"core/a.c": jsonio.sha256_hex(b"a"), "gone.c": "0"},
                             None):
                with self.subTest(recorded=recorded), self.assertRaises(InternalError), \
                        mock.patch.object(graph_judges.grade_context, "product_files", return_value=recorded):
                    graph_judges.product_files(g)

    def test_the_buckfiles_view_of_the_graph_engine_is_written_from_the_clone(self):
        g = SimpleNamespace(work=str(self.tmp), tree="/nowhere", product_paths=["BUCK", "core/back\\slash.txt"],
                            args=SimpleNamespace(product="p.toml"), gitfacts="gf")
        plan = graph_plan.Plan(g, layout_of({}))
        with mock.patch.object(graph_judges, "product_files", return_value={"BUCK": b"b", "core/back\\slash.txt": b"x"}), \
                mock.patch.object(shutil, "copyfile", side_effect=AssertionError("a file of the tree was read")):
            roles = plan._buckfiles_inputs(g)
        self.assertEqual((Path(roles["view"]) / "core" / "back\\slash.txt").read_bytes(), b"x")
        self.assertEqual((Path(roles["view"]) / "BUCK").read_bytes(), b"b")

    def test_a_starlark_string_reads_back_as_written(self):
        for text, spelled in (("a", '"a"'), ('q"b\\s', '"q\\"b\\\\s"'), ("\u00fc", '"\\u00fc"'),
                              ("\U0001f600", '"\\U0001f600"'), ("\n", '"\\u000a"')):
            with self.subTest(text=text):
                self.assertEqual(grade_packages.starlark_string(text), spelled)
        with self.assertRaises(InternalError):
            grade_packages.starlark_string("x\udcff")

    def test_a_role_that_does_not_exist_is_named_and_laid_out_as_nothing(self):
        package = graph_judges.Package()
        roles = package.add(graph_plan.Judging("tests-stub", judge_cmd.BY_GATE["tests-stub"], {
            "task": str(self.tmp / "none.toml"), "release": None, "san": None, "expected": str(self.tmp / "e.json"),
            "previous": str(self.tmp / "p.json")}))
        self.assertEqual(roles["task"], "task/none.toml")
        self.assertIsNone(roles["release"])
        self.assertEqual(self.layout(package)["files"], {})
        self.assertIn("blobs = []", package.calls[0])

    def test_an_empty_directory_role_is_laid_out_empty(self):
        (self.tmp / "results").mkdir()
        package = graph_judges.Package()
        roles = package.add(graph_plan.Judging("tests-release", judge_cmd.BY_GATE["tests-release"], {
            "task": None, "results": str(self.tmp / "results"), "expected": None, "previous": None, "approvals": None}))
        self.assertEqual(roles["results"], "results")
        self.assertEqual(self.layout(package)["empty"], ["results"])

    def test_refused_inputs(self):
        (self.tmp / "d").mkdir()
        os.symlink("/etc/passwd", self.tmp / "d" / "link")
        for roles in ({"facts": str(self.tmp / "d")}, {"third_party": str(self.tmp)}):
            with self.subTest(roles=roles), self.assertRaises(InternalError):
                graph_judges.Package().add(graph_plan.Judging("semantic-suppressions", judge_cmd.BY_GATE["symbols"], roles))
        with self.assertRaises(InternalError):
            graph_judges.Package().add(graph_plan.Judging("fuzz", SimpleNamespace(__name__="rigor_lib.nowhere"), {}))

    def test_every_judge_has_its_closure_and_the_closure_holds_its_lists(self):
        closures = dict(self.library.closures)
        for name, closure in graph_judges.CLOSURES.items():
            with self.subTest(judge=name):
                self.assertEqual(closures[closure], name)
                module = judge_cmd.BY_GATE[[g for g, m in judge_cmd.BY_GATE.items() if m.__name__ == "rigor_lib." + name][0]]
                if graph_judges.THIRD_PARTY in module.ROLES:
                    files = pydeps.closure_files(self.library, closure)
                    for listed in ("third_party/ALLOWED_LABELS", "third_party/ALLOWED_TEST_LABELS"):
                        self.assertIn(listed, files)
        staged = {m.__name__.rpartition(".")[2] for gate, m in judge_cmd.BY_GATE.items()
                  if gate in graph_plan_gates()}
        self.assertEqual(staged, set(graph_judges.CLOSURES))


def graph_plan_gates():
    from rigor_lib import graph_engine
    return [gate for gate in graph_engine.STAGED if gate not in graph_engine.DRIVER]
