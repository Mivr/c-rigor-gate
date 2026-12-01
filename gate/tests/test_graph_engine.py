"""The graph engine of `rigor grade` (#364, part (a); docs/grade.md "Engines").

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
from rigor_lib import grade_structure, graph_engine, graph_plan, jsonio, judge_cmd, judge_io
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_judges import cases, closure_of, pydeps

ROOT = GATE_DIR.parent
RULE = (ROOT / "rules" / "grade_graph.bzl").read_text(encoding="utf-8")


def rule_entry():
    """The program `rigor_judge` runs (`_ENTRY` of rules/grade_graph.bzl), as Python text."""
    block = RULE.split("_ENTRY = \"\\n\".join([", 1)[1].split("\n])", 1)[0]
    return "\n".join(json.loads(line.strip().rstrip(",")) for line in block.strip().splitlines())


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

        def build(stage, requests, evidence=None):
            order.append(sorted(label for r in requests for label in r.labels))
            stage.code, stage.report, stage.counts = 0, {}, {}

        g = SimpleNamespace(status={"assemble": "PASS", "toolchain": "PASS"}, tree="/tree", work="/work",
                            args=SimpleNamespace(uncached=False))
        with mock.patch.object(graph_layout, "query", return_value=layout_of({})), \
                mock.patch.object(graph_plan.Plan, "request", request), \
                mock.patch.object(graph_evidence.Stage, "build", build), \
                mock.patch.object(grade_structure, "write_package", lambda tree, modules: order.append("gate-structure")), \
                mock.patch.object(graph_plan.Plan, "collect", lambda plan, stage: setattr(plan, "e1", stage)), \
                mock.patch.object(graph_judges, "run", return_value={}):
            stages = graph_engine.Stages(g)
        self.assertEqual(order, [["root//a:a_facts", "root//a:a_results", "root//a:a_results"], "gate-structure",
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

        def run_buck(tree, argv):
            commands.append(argv)
            return 0, "", ""

        with mock.patch.object(grade_packages, "write", lambda tree, package, files: written.append((package, files))), \
                mock.patch.object(grade_build, "run_buck", run_buck), \
                mock.patch.object(grade_build, "what_ran", return_value=[]), \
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


class Judgement(TempDirTestCase):
    def args(self, inputs, out, outputs=()):
        return (["--inputs", inputs, "--root", str(self.tmp), "--out", out]
                + [item for name, path in outputs for item in ("--output", "%s=%s" % (name, path))])

    def manifest(self, gate, roles):
        path = str(self.tmp / ("%s.manifest.json" % gate))
        Path(path).write_bytes(judge_io.manifest_bytes(gate, roles))
        return path

    def test_every_outcome_is_a_document_and_the_action_succeeds(self):
        build = judge_cmd.BY_GATE["build"]
        (self.tmp / "status.json").write_bytes(jsonio.canonical_dumps({"query": "failed", "targets": [], "modes": {}}))
        out = str(self.tmp / "j.json")
        self.assertEqual(judge_io.action(build, self.args(self.manifest("build", {"status": "status.json"}), out)), 0)
        result, error = judge_io.read_judgement(Path(out).read_bytes(), "build")
        self.assertEqual((result.status, error), ("FAIL", None))
        self.assertEqual(result.to_json_bytes(), build.judge_status(json.loads((self.tmp / "status.json").read_text()))
                         .to_json_bytes())
        (self.tmp / "status.json").write_bytes(b"{")
        path = self.manifest("build", {"status": "status.json"})
        judge_io.action(build, self.args(path, out))
        result, error = judge_io.read_judgement(Path(out).read_bytes(), "build")
        self.assertIsNone(result)
        with self.assertRaises(Exception) as raised:   # what the in-process grade records for the same input
            judge_io.judge(build, judge_io.parse_manifest(Path(path).read_bytes(), str(self.tmp)))
        self.assertEqual(error, judge_io.error_text(raised.exception))

    def test_an_error_reads_as_the_in_process_grade_writes_it(self):
        exc = InternalError("x: y")
        self.assertEqual(judge_io.error_text(exc), "InternalError: x: y")
        self.assertEqual(judge_io.failed("g", exc).metadata, {"error": judge_io.error_text(exc)})

    def test_not_run_and_declared_outputs(self):
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={}, OUTPUTS=("table",),
                                 judge=lambda manifest: None)
        out, table = str(self.tmp / "j.json"), str(self.tmp / "t")
        judge_io.action(module, self.args(self.manifest("fake", {}), out, [("table", table)]))
        self.assertEqual(judge_io.read_judgement(Path(out).read_bytes(), "fake"), (None, None))
        self.assertEqual(Path(table).read_bytes(), b"")
        module.judge = lambda manifest: (GateResult("fake", [], {}), {"table": b"rows"})
        judge_io.action(module, self.args(self.manifest("fake", {}), out, [("table", table)]))
        self.assertEqual(Path(table).read_bytes(), b"rows")
        self.assertEqual(judge_io.read_judgement(Path(out).read_bytes(), "fake")[0].status, "PASS")

    def test_a_memory_error_fails_the_action_instead_of_being_cached(self):
        def exhausted(manifest):
            raise MemoryError()
        module = SimpleNamespace(__name__="rigor_lib.fake", GATES=("fake",), ROLES={}, judge=exhausted)
        with self.assertRaises(MemoryError):
            judge_io.action(module, self.args(self.manifest("fake", {}), str(self.tmp / "j.json")))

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

    def lay_out(self, package, call_roles, judging, inputs):
        """The input directory `rigor_judge` makes of the package's call (files, empty directories, third_party)."""
        call = package.calls[-1]
        files = eval(call.split("files = ", 1)[1].split(",\n    empty_dirs", 1)[0])   # Starlark dict = Python dict
        empty = eval(call.split("empty_dirs = ", 1)[1].split(",\n    third_party", 1)[0])
        for path, source in files.items():
            target = inputs / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(package.blobs[source[len(graph_judges.INPUTS) + 1:]])
        for path in empty:
            (inputs / path).mkdir(parents=True, exist_ok=True)
        if call_roles.get(graph_judges.THIRD_PARTY):
            shutil.copytree(judging.roles[graph_judges.THIRD_PARTY], inputs / graph_judges.THIRD_PARTY)

    def judged(self, manifest, module, label):
        """The action's (GateResult, error, work dir) for the recorded `manifest`, laid out and judged as J1 does."""
        name = module.__name__.rpartition(".")[2]
        judging = graph_plan.Judging(manifest.gate, module, manifest.inputs, outputs=tuple(getattr(module, "OUTPUTS", ())))
        package = graph_judges.Package()
        third_party = manifest.inputs.get(graph_judges.THIRD_PARTY)
        with mock.patch.object(facts_third_party, "DEFAULT_DIR", third_party or "/nowhere"):
            roles = package.add(judging)
        work = self.sub("case-" + label)
        inputs = work / "inputs"
        inputs.mkdir()
        self.lay_out(package, roles, judging, inputs)
        (work / "manifest.json").write_bytes(json.dumps({"gate": manifest.gate, "inputs": roles, "schema": 1}).encode())
        out = work / "judgement.json"
        command = [sys.executable, "-I", "-S", "-B", "-c", rule_entry(), str(self.closure(name) / "gate"),
                   "rigor_lib." + name, "--inputs", str(work / "manifest.json"), "--root", str(inputs), "--out", str(out)]
        for output in judging.outputs:
            command += ["--output", "%s=%s" % (output, work / output)]
        done = subprocess.run(command, cwd=str(work), capture_output=True, text=True, timeout=300,
                              env={"PATH": "/usr/bin:/bin"})
        self.assertEqual(done.returncode, 0, done.stderr)
        result, error = judge_io.read_judgement(out.read_bytes(), manifest.gate)
        return result, error, work

    def test_every_recorded_judgement_is_judged_alike_by_the_action(self):
        judged = set()
        for index, case in enumerate(cases()):
            module = case.module()
            name = module.__name__.rpartition(".")[2]
            if name not in graph_judges.CLOSURES:
                continue   # a judge of part (b): it still runs in process
            judged.add(name)
            with self.subTest(case=case.name):
                result, error, work = self.judged(case.manifest(), module, str(index))
                self.assertIsNone(error)
                self.assertEqual(result.to_json_bytes().decode(), case.expected.decode())
                for output, data in case.outputs().items():
                    self.assertEqual((work / output).read_bytes(), data)
        self.assertEqual(judged, set(graph_judges.CLOSURES))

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
                mock.patch.object(graph_evidence, "read_report", return_value=({}, {})), \
                mock.patch.object(grade_packages, "label", lambda label, tree: "project//grade/x" + label[1:]):
            graph_judges.run(g, {"contract": judging}, True)
            self.assertEqual(primed, [])
            self.assertIn("--no-remote-cache", ran[0])
            graph_evidence.Stage("/tree", str(self.tmp), True).build([graph_evidence.Request("linux_release", ("root//a:b",))])
            self.assertEqual(primed, ["/tree"])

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
        self.assertIn('"facts/000.json": "in/%s"' % jsonio.sha256_hex(b"{}"), call)
        self.assertIn('empty_dirs = ["facts/empty"]', call)
        self.assertIn('third_party = "third_party"', call)
        self.assertIn('closure = "gate//gate/rigor_lib:judge_semantic_suppressions"', call)
        names = [path for path, _ in package.files()]
        self.assertEqual(names[0], "BUCK")
        self.assertTrue(all(re.fullmatch(r"in/[0-9a-f]{64}", name) for name in names[1:]), names)

    def test_a_role_that_does_not_exist_is_named_and_laid_out_as_nothing(self):
        package = graph_judges.Package()
        roles = package.add(graph_plan.Judging("tests-stub", judge_cmd.BY_GATE["tests-stub"], {
            "task": str(self.tmp / "none.toml"), "release": None, "san": None, "expected": str(self.tmp / "e.json"),
            "previous": str(self.tmp / "p.json")}))
        self.assertEqual(roles["task"], "task/none.toml")
        self.assertIsNone(roles["release"])
        self.assertIn("files = {}", package.calls[0])

    def test_an_empty_directory_role_is_laid_out_empty(self):
        (self.tmp / "results").mkdir()
        package = graph_judges.Package()
        roles = package.add(graph_plan.Judging("tests-release", judge_cmd.BY_GATE["tests-release"], {
            "task": None, "results": str(self.tmp / "results"), "expected": None, "previous": None, "approvals": None}))
        self.assertEqual(roles["results"], "results")
        self.assertIn('empty_dirs = ["results"]', package.calls[0])

    def test_refused_inputs(self):
        (self.tmp / "d").mkdir()
        os.symlink("/etc/passwd", self.tmp / "d" / "link")
        for roles in ({"facts": str(self.tmp / "d")}, {"third_party": str(self.tmp)}):
            with self.subTest(roles=roles), self.assertRaises(InternalError):
                graph_judges.Package().add(graph_plan.Judging("semantic-suppressions", judge_cmd.BY_GATE["symbols"], roles))
        with self.assertRaises(InternalError):
            graph_judges.Package().add(graph_plan.Judging("fuzz", judge_cmd.BY_GATE["fuzz"], {}))

    def test_every_judge_of_part_a_has_its_closure_and_the_closure_holds_its_lists(self):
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
