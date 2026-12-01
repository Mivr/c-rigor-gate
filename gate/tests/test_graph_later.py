"""The graph engine's gates after `tests-stub` and its counting (#364, part (b); docs/grade.md "Engines").

What runs Buck2 is proven by the canary pack and `selftest/grade.sh` with `--engine graph`, compared with the
in-process engine by `tools/engine_compare.py` and `selftest/grade_engine.sh`. Here, without Buck2:

* graph_events: a build's event log read as `buck2 log what-ran` reads it;
* stage Q: the later planners' queries are answered as Buck2 answers them, the layout of `mutants` included;
* stage E2: what each in-process build of the later gates would have built, and only when it can be used;
* stage J2: the batch, the witness tree kept out of it, `mutants-witness` reading the head's judgement in the same build
  and gated at its turn, and that judgement read without the driver's metadata alike;
* the in-process moments of `gate-perf`, which the layouts read.
"""

import gzip
import inspect
import json
import os
import re
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import baselines, grade_build, grade_context, grade_fuzz, grade_judge, grade_mutants, grade_sim
from rigor_lib import grade_witness, graph_engine, graph_evidence, graph_events, graph_judges, graph_later, graph_layout
from rigor_lib import graph_plan, judge_io, mutants_judge, mutants_plan, perf_gate
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_judges import cases

ROOT = GATE_DIR.parent
RULE = (ROOT / "rules" / "grade_graph.bzl").read_text(encoding="utf-8")
CONFIG = "toolchains//:linux_release#e2375fbe4e23c7fb"
# The driver's metadata of a `mutants` result, which the head's judgement document of J2 does not hold.
HEAD_DRIVER = {"seconds", "executed_actions", "cached_actions", "exit_code", "chunks", "retried", "package_sha256",
               "stderr_tail"}


def action(package, name, category, identifier, command=None, config=CONFIG):
    """A SpanEnd of an ActionExecution as Buck2 writes it in a JSON-lines event log."""
    commands = [] if command is None else [{"details": {"command_kind": {"command": command}}}]
    return {"Event": {"data": {"SpanEnd": {"data": {"ActionExecution": {
        "key": {"owner": {"TargetLabel": {"label": {"package": package, "name": name},
                                          "configuration": {"full_name": config}}}},
        "name": {"category": category, "identifier": identifier}, "commands": commands}}}}}}


def write_log(path, events):
    with gzip.open(path, "wt", encoding="utf-8") as handle:
        handle.write(json.dumps({"command_line_args": ["buck2", "build"]}) + "\n")
        for event in events:
            handle.write(json.dumps(event) + "\n")


class Events(TempDirTestCase):
    def test_a_log_reads_as_buck2_log_what_ran_prints_it(self):
        path = str(self.tmp / ("b1" + graph_events.SUFFIX))
        write_log(path, [
            {"Event": {"data": {"SpanStart": {"data": {"Analysis": {}}}}}},
            action("product//core", "core_facts", "symlinked_dir", "blobs"),
            action("product//core", "core_facts", "c_facts", "", {"RemoteCommand": {"cache_hit": True}}),
            action("project//grade/product/gate-judges", "j_build", "rigor_judge", "build",
                   {"RemoteCommand": {"cache_hit": False}}),
            action("gate//rt", "require", "cxx_compile", "a.c", {"LocalCommand": {}}),
        ])
        self.assertEqual(graph_events.what_ran(path, "product"), [
            ("root//core:core_facts (%s) (c_facts)" % CONFIG, "cache"),
            ("project//grade/product/gate-judges:j_build (%s) (rigor_judge build)" % CONFIG, "re"),
            ("gate//rt:require (%s) (cxx_compile a.c)" % CONFIG, "local")])
        self.assertEqual(graph_events.counts(graph_events.what_ran(path, "product")), (2, 1))

    def test_the_counts_of_a_stage_come_from_its_own_log(self):
        stage = graph_evidence.Stage("/tree", str(self.tmp), False, "b2")
        write_log(stage.events(), [action("product//a", "a_facts", "c_facts", "", {"RemoteCommand": {"cache_hit": True}})])
        with mock.patch.object(grade_build, "run_buck", return_value=(0, "", "")) as run, \
                mock.patch.object(graph_evidence, "read_report", return_value=({}, {})), \
                mock.patch.object(graph_evidence.grade_context, "tree_cell", return_value="product"):
            stage.build([graph_evidence.Request("linux_release", ("root//a:a_facts",))])
        argv = run.call_args[0][1]
        self.assertEqual(argv[argv.index("--event-log") + 1], stage.events())
        self.assertNotIn("log", argv)
        self.assertEqual(stage.counts, {("root//a:a_facts", "linux_release"): (0, 1)})

    def test_an_unreadable_log_is_an_internal_error(self):
        bad = self.tmp / ("x" + graph_events.SUFFIX)
        bad.write_bytes(b"not gzip")
        for path in (str(bad), str(self.tmp / "missing.json-lines.gz")):
            with self.subTest(path=path), self.assertRaises(InternalError):
                graph_events.what_ran(path, "product")


# --------------------------------------------------------------------------------------------------- stage Q

PRODUCT = {
    "root//core:core": {"buck.type": "cxx_library", "deps": ["gate//third_party/a:a", "toolchains//:odd"],
                        "exported_deps": [], "srcs": ["root//core/core.c"]},
    "root//core:core_mutsrc": {"buck.type": "mutsrc", "deps": [], "srcs": ["root//core/core.c"]},
    "root//core:core_test": {"buck.type": "cxx_test", "deps": ["root//core:core"], "srcs": []},
    "root//core:core_test_results": {"buck.type": "ctest_results", "test": "root//core:core_test", "threads": False},
    "root//app:app": {"buck.type": "cxx_binary", "deps": ["root//core:core"], "srcs": []},
    "root//fz:fz__bin": {"buck.type": "cxx_binary", "deps": ["root//core:core"], "srcs": []},
    "root//fz:fz": {"buck.type": "fuzz_run", "binary": "root//fz:fz__bin"},
    "root//sm:sm": {"buck.type": "sim_merge"},
    "root//sm:sm_run": {"buck.type": "sim_run", "binary": "root//app:app"},
}
PERF = {"root//gate-perf:core_perf": {"buck.type": "cxx_binary", "deps": ["root//core:core"], "srcs": []}}
EXTERNAL = {"gate//third_party/a:a": {"buck.type": "cxx_library", "deps": ["gate//third_party/b:b"], "exported_deps": []},
            "gate//third_party/b:b": {"buck.type": "prebuilt_cxx_library", "deps": [], "exported_deps": []},
            "gate//rt:not_a_library": {"buck.type": "genrule", "deps": []}}
ELSEWHERE = {"toolchains//:odd": {"deps": [], "exported_deps": []}}


def answer(argv, perf):
    """What Buck2 answers each query `grade_mutants.read_layout` asks, from the same targets."""
    expression = argv[1]
    regex = argv[argv.index("--output-attribute") + 1] if "--output-attribute" in argv else None
    if expression.startswith("kind('%s', set(" % graph_layout.EXTERNAL_KINDS):
        asked = expression.split("set(", 1)[1].rstrip(")").split()
        found = {label: {k: v for k, v in entry.items() if re.search(regex, k)} for label, entry in
                 {**EXTERNAL, **ELSEWHERE}.items() if label in asked and entry.get("buck.type", "cxx_library") != "genrule"}
        return json.dumps(found)
    pattern, scope = re.fullmatch(r"kind\('?(.*?)'?, (.*)\)", expression).groups()
    targets = dict(PRODUCT, **(PERF if perf and "gate-perf" in scope else {}))
    chosen = {label: entry for label, entry in targets.items() if re.search(pattern, entry["buck.type"])}
    if regex is None:
        return "".join(label + "\n" for label in chosen)
    return json.dumps({label: {k: v for k, v in entry.items() if k != "buck.type" and re.search(regex, k)}
                       for label, entry in chosen.items()})


class StageQ(TempDirTestCase):
    def test_the_later_patterns_are_the_planners_own(self):
        self.assertEqual(graph_layout.FUZZ, grade_fuzz.KIND)
        self.assertEqual(graph_layout.SIM, grade_sim.KIND)
        self.assertEqual(graph_layout.EXTERNAL_KINDS, grade_mutants._EXTERNAL_KINDS)
        source = inspect.getsource(grade_mutants.read_layout)
        for text in ("kind(%s, " % graph_layout.MODULES, "kind(%s, " % graph_layout.BINARIES, '"%s"' % graph_layout.TEST_ATTRIBUTE,
                     "kind(%s, //...)" % graph_layout.FUZZ, "kind(%s, //...)" % graph_layout.SIM_RUN,
                     '"%s"' % graph_layout.MODULE_ATTRIBUTES, '"%s"' % graph_layout.BINARY_ATTRIBUTE):
            self.assertIn(text, source)
        self.assertIn('"%s"' % graph_layout.LINK_ATTRIBUTES, inspect.getsource(grade_mutants.query_libraries))
        expression = graph_layout.union_expression("project//grade/p/gate-perf/...")
        for pattern in graph_layout.PATTERNS:
            self.assertIn("(?:%s)" % pattern.strip("'\""), expression)
        self.assertIn("project//grade/p/gate-perf/...", expression)
        for later in (graph_layout.FUZZ, graph_layout.SIM, graph_layout.SIM_RUN, graph_layout.MODULES,
                      graph_layout.BINARIES):
            self.assertIn(later, graph_layout.PATTERNS)
        for base in graph_layout.EXTERNAL:
            self.assertIn(base + "/...", expression)

    def layouts(self, perf):
        """(read_layout's Layout from Buck2's answers, the graph engine's from stage Q) over the same targets."""
        run = grade_build.TreeRun("/tree", "/work")
        with mock.patch.object(grade_build, "run_buck", lambda tree, argv: (0, answer(argv, perf), "")), \
                mock.patch.object(grade_mutants.grade_packages, "exists", return_value=perf), \
                mock.patch.object(grade_mutants.grade_packages, "label", lambda text, tree: "project//grade/p" + text[1:]), \
                mock.patch.object(grade_mutants.grade_packages, "shown", lambda text, tree: text):
            inprocess = grade_mutants.read_layout(run)
        layout = graph_layout.Layout(PRODUCT, None, PERF, EXTERNAL)
        asked = []

        def elsewhere(tree, labels, flags=()):
            asked.append((labels, flags))
            return {label: ELSEWHERE[label] for label in labels if label in ELSEWHERE}
        later = graph_later.Later(SimpleNamespace(tree="/tree"), SimpleNamespace(plan=SimpleNamespace(layout=layout),
                                                                              flags=["-c", "x=y"]))
        later.perf_present = perf
        with mock.patch.object(grade_mutants, "query_libraries", elsewhere):
            graph = later.layout("/tree")
        return inprocess, graph, asked

    def test_the_layout_of_mutants_is_read_layout_s_with_and_without_gate_perf(self):
        for perf in (False, True):
            with self.subTest(perf=perf):
                inprocess, graph, asked = self.layouts(perf)
                self.assertEqual(graph, inprocess)
                self.assertEqual(asked, [(["toolchains//:odd"], ["-c", "x=y"])])   # outside Q: asked of Buck2
                self.assertEqual("//gate-perf:core_perf" in graph.binaries, perf)
                self.assertIn("gate//third_party/b:b", graph.external)   # the second hop, from Q

    def test_a_label_q_does_not_cover_is_never_answered_from_it(self):
        layout = graph_layout.Layout({}, None, {}, EXTERNAL)
        self.assertTrue(graph_layout.covered("gate//third_party/a:a"))
        self.assertTrue(graph_layout.covered("gate//rt:require"))
        self.assertFalse(graph_layout.covered("gate//rtx:y"))
        # every library of the gate cell a macro links into a product (rules/*.bzl) is Q's, so no grade asks Buck2 again
        for path in sorted((ROOT / "rules").glob("*.bzl")):
            for label in re.findall(r'"(gate//[a-z_/]*:[a-z_]*)"', path.read_text(encoding="utf-8")):
                self.assertTrue(graph_layout.covered(label), (path.name, label))
        self.assertFalse(graph_layout.covered("toolchains//:odd"))
        with self.assertRaises(InternalError):
            layout.libraries(["toolchains//:odd"])
        self.assertEqual(layout.libraries(["gate//rt:not_a_library", "gate//third_party/b:b"]),
                         {"gate//third_party/b:b": {"deps": [], "exported_deps": []}})

    def test_gate_perf_is_queried_only_while_it_exists(self):
        commands = []

        def run_buck(tree, argv):
            commands.append(argv)
            return 0, "{}", ""
        for exists in (False, True):
            with mock.patch.object(graph_layout.grade_packages, "exists", return_value=exists), \
                    mock.patch.object(graph_layout.grade_packages, "label", lambda text, tree: "project//grade/p" + text[1:]), \
                    mock.patch.object(graph_layout.grade_packages, "shown", lambda text, tree: text), \
                    mock.patch.object(grade_build, "run_buck", run_buck):
                graph_layout.query("/tree", ["-c", "rigor.sim_salt=ab"])
        self.assertNotIn("gate-perf", commands[0][1])
        self.assertIn("project//grade/p/gate-perf/...", commands[1][1])
        self.assertEqual(commands[0][-2:], ["-c", "rigor.sim_salt=ab"])

    def test_q_parts_the_product_gate_perf_and_other_cells(self):
        layout = graph_layout.parse(json.dumps({**PRODUCT, **PERF, **EXTERNAL}))
        self.assertEqual(set(layout.targets), set(PRODUCT))
        self.assertEqual(set(layout.perf), set(PERF))
        self.assertEqual(set(layout.external), set(EXTERNAL))
        self.assertNotIn("root//gate-perf:core_perf", layout.labels(graph_layout.BINARIES))
        self.assertIn("root//gate-perf:core_perf", layout.with_perf(graph_layout.BINARIES))


# --------------------------------------------------------------------------------------------------- stage E2

class StageE2(TempDirTestCase):
    def grading(self, **status):
        return SimpleNamespace(tree="/tree", work=str(self.tmp), status=status, args=SimpleNamespace(task="t.toml"),
                               selected=None, perf=None)

    def test_the_sim_flags_of_the_in_process_builds_are_on_every_command(self):
        policy = SimpleNamespace(soak_required=lambda tier: 3)
        with mock.patch.object(grade_sim, "_salt_hex", return_value="ab12"), \
                mock.patch.object(graph_later.sim_policy, "load_policy", return_value=policy), \
                mock.patch.object(graph_later.grade_tier, "tier_of", return_value="nightly"), \
                mock.patch.object(graph_later.grade_policy, "policy_path", return_value="p"):
            self.assertEqual(graph_later.config_flags(self.grading()),
                             ["-c", "rigor.sim_salt=ab12", "-c", "rigor.sim_soak_days=3"])
        source = inspect.getsource(grade_sim._build)
        self.assertIn('"rigor.sim_salt=" + salt_hex', source)
        self.assertIn('"rigor.sim_soak_days=%d" % soak_days', source)
        with mock.patch.object(grade_sim, "_salt_hex", side_effect=InternalError("bad salt")):
            self.assertEqual(graph_later.config_flags(self.grading()), [])
        stage = graph_evidence.Stage("/tree", str(self.tmp), False, "b3", ["-c", "rigor.sim_salt=ab12"])
        with mock.patch.object(grade_build, "run_buck", return_value=(0, "", "")) as run, \
                mock.patch.object(graph_events, "what_ran", return_value=[]), \
                mock.patch.object(graph_evidence, "read_report", return_value=({}, {})), \
                mock.patch.object(graph_evidence.grade_context, "tree_cell", return_value="p"):
            stage.build([], ["x"])
        self.assertIn("rigor.sim_salt=ab12", run.call_args[0][1])
        self.assertFalse(run.call_args[1]["compiles"])   # judges alone: the daemon is not primed

    def test_each_request_is_the_in_process_build_s(self):
        later = graph_later.Later(self.grading(), None)
        labels = {grade_fuzz.KIND: ["root//f:f"], grade_sim.KIND: ["root//s:s", "root//s:t"]}
        policy = SimpleNamespace(soak_required=lambda tier: 2, target="//s:t")
        with mock.patch.object(later, "_labels", lambda kind: labels[kind]), \
                mock.patch.object(graph_later.sim_policy, "load_policy", return_value=policy), \
                mock.patch.object(graph_later.grade_tier, "tier_of", return_value="nightly"), \
                mock.patch.object(graph_later.grade_policy, "policy_path", return_value="p"):
            later._request_fuzz()
            later._request_sim()
        self.assertEqual(later.requests["fuzz"], graph_evidence.Request("linux_fuzz", tuple(
            "root//f:f[%s]" % name for name in grade_fuzz.OUTPUTS)))
        san = later.requests["sim-san"]
        self.assertEqual(san.platform, "linux_san")
        self.assertIn("root//s:t[soak]", san.labels)
        self.assertNotIn("root//s:s[soak]", san.labels)
        self.assertEqual(later.requests["sim-release"].labels, ("root//s:s[hashes]", "root//s:t[hashes]"))

    def test_the_mutants_chunks_are_the_in_process_chunks(self):
        modules = [SimpleNamespace(label="//m:m%02d" % i, perf=i % 5 == 0) for i in range(14)]
        with mock.patch.object(graph_later.grade_packages, "label", lambda text, tree: "project//grade/p" + text[1:]), \
                mock.patch.object(graph_later.mutants_plan, "target_label", lambda m: "//gate-mutants:" + m.label[5:]):
            requests = graph_later.Later._chunk_requests("mutants", "/tree", modules)
        wanted = []

        def build(tree, argv):
            wanted.append([a for a in argv if a.startswith("project//")])
            return 0, "", ""
        run = grade_build.TreeRun("/tree", str(self.tmp))
        labels = ["//gate-mutants:" + m.label[5:] for m in modules]
        perf = {i: labels[i] + "[perf]" for i, m in enumerate(modules) if m.perf}
        with mock.patch.object(grade_build, "run_buck", build), \
                mock.patch.object(grade_build, "action_counts", return_value=(0, 0)), \
                mock.patch.object(grade_build, "read_report", return_value={}), \
                mock.patch.object(grade_mutants.grade_packages, "label", lambda text, tree: "project//grade/p" + text[1:]):
            for number, indexes in enumerate(grade_mutants.chunks_of(len(modules))):
                grade_mutants._build_chunk(run, [], number, indexes, labels, perf)
        self.assertEqual([list(r.labels) for _, r in sorted(requests.items())], wanted)
        self.assertEqual(len(requests), 2)

    def test_e2_is_built_only_when_the_head_built_and_its_tests_can_pass(self):
        stages = graph_engine.Stages.__new__(graph_engine.Stages)
        verdicts = {"tests-release": GateResult("tests-release", [], {}), "tests-san": GateResult("tests-san", [], {})}
        stages.step = lambda gate: (lambda g: verdicts[gate])
        passing = dict(assemble="PASS", buckfiles="PASS", build="PASS", toolchain="PASS")
        with mock.patch.object(baselines, "apply", lambda g, result: result):
            self.assertTrue(stages.buildable(self.grading(**passing)))
            self.assertFalse(stages.buildable(self.grading(**dict(passing, toolchain="FAIL"))))
            self.assertFalse(stages.buildable(self.grading(**dict(passing, build="FAIL"))))
            verdicts["tests-san"] = GateResult("tests-san", [finding("test-failed")], {})
            self.assertFalse(stages.buildable(self.grading(**passing)))
            verdicts["tests-san"] = None
            self.assertFalse(stages.buildable(self.grading(**passing)))

    def test_no_build_for_a_test_author_or_a_head_that_cannot_pass(self):
        later = graph_later.Later(self.grading(), None)
        called = []
        for name in ("_request_fuzz", "_request_sim", "_request_oracle", "_request_perf", "_request_mutants"):
            setattr(later, name, lambda name=name: called.append(name))
        self.assertEqual(later.requests_of(False), [])
        with mock.patch.object(graph_later.role_judge, "is_test_author", return_value=True):
            self.assertEqual(later.requests_of(True), [])
        self.assertEqual(called, [])
        with mock.patch.object(graph_later.role_judge, "is_test_author", return_value=False):
            later.requests_of(True)
        self.assertEqual(len(called), 5)

    def test_evidence_another_mode_needs_rewrites_gate_evidence_with_what_it_held(self):
        written = []
        first = graph_evidence.Request("linux_san", ("root//a:a_results",))
        later = graph_evidence.Request("linux_fuzz", ("root//f:f[verdict]",))
        with mock.patch.object(graph_evidence.grade_packages, "write", lambda tree, package, files: written.append(
                    files[0][1].decode())), \
                mock.patch.object(graph_evidence.grade_packages, "remove", lambda tree, package: written.append("rm")), \
                mock.patch.object(graph_evidence.grade_context, "tree_cell", return_value="p"), \
                mock.patch.object(graph_evidence.Stage, "build", lambda stage, requests, extra=(): None):
            builds = graph_evidence.Builds("/tree", "/work", False, [], prefix="b")
            builds.build([first])
            builds.build([], ["judge"])
            builds.build([later])
        self.assertEqual(len(written), 3)
        self.assertEqual(written[1], "rm")
        self.assertIn('platform = "linux_san"', written[2])
        self.assertIn('platform = "linux_fuzz"', written[2])
        self.assertIn('"linux_fuzz": _evidence_fuzz', RULE)


# --------------------------------------------------------------------------------------------------- stage J2

class AfterRole(TempDirTestCase):
    def test_the_head_s_result_is_laid_out_and_a_gate_without_one_is_null(self):
        manifest = judge_io.Manifest("mutants-witness", {"head": None, "task": "/x"})
        result = GateResult("mutants", [], {"modules": {}, "approvals_used": []})
        made = judge_io.after_role(manifest, str(self.tmp), "head", judge_io.judgement_bytes(result))
        self.assertEqual(Path(made.inputs["head"]).read_bytes(), result.to_json_bytes())
        self.assertEqual(Path(made.inputs["head"]).name, "mutants.json")
        for document in (judge_io.judgement_bytes(None), judge_io.judgement_bytes(None, "InternalError: x")):
            self.assertIsNone(judge_io.after_role(manifest, str(self.sub("n")), "head", document).inputs["head"])
        with self.assertRaises(InternalError):
            judge_io.after_role(judge_io.Manifest("g", {"head": "/given"}), str(self.tmp), "head", b"{}")
        # the gate is the one `AFTER` names for the role, never the one the document says
        other = judge_io.judgement_bytes(GateResult("fuzz", [], {}))
        for wrong, document in ((manifest, other), (judge_io.Manifest("perf", {"head": None}),
                                                     judge_io.judgement_bytes(result))):
            with self.assertRaises(InternalError):
                judge_io.after_role(wrong, str(self.sub("w%d" % len(list(self.tmp.iterdir())))), "head", document)
        self.assertEqual(judge_io.AFTER, {("mutants-witness", "head"): "mutants"})
        self.assertIn('cmd_args("--after"', RULE)
        self.assertIn('"after": attrs.dict(attrs.string(), attrs.dep(), default = {})', RULE)

    def test_the_judge_target_names_the_judge_it_reads(self):
        package = graph_judges.Package()
        judging = graph_plan.Judging("mutants-witness", mutants_judge, {role: None for role in mutants_judge.ROLES},
                                     after={"head": "mutants"})
        package.add(judging)
        self.assertIn('    after = {"head": ":j_mutants"},\n', package.calls[-1])
        judging.roles["head"] = "/given"
        with self.assertRaises(InternalError):
            graph_judges.Package().add(judging)
        judging.roles["head"], judging.after = None, {"head": "fuzz"}
        with self.assertRaises(InternalError):
            graph_judges.Package().add(judging)

    def test_mutants_witness_judges_the_head_alike_without_the_driver_s_metadata(self):
        driver = HEAD_DRIVER
        compared = 0
        for case in cases():
            manifest = case.manifest()
            if manifest.gate != "mutants-witness" or manifest.inputs["head"] is None:
                continue
            with self.subTest(case=case.name):
                head = json.loads(Path(manifest.inputs["head"]).read_text())
                head["metadata"] = {k: v for k, v in head["metadata"].items() if k not in driver}
                stripped = self.tmp / ("%d.json" % compared)
                stripped.write_text(json.dumps(head))
                result, _ = judge_io.judge(mutants_judge, judge_io.Manifest(manifest.gate, dict(manifest.inputs,
                                                                                                 head=str(stripped))))
                self.assertEqual(result.to_json_bytes(), case.expected)
                compared += 1
        self.assertGreaterEqual(compared, 2)

    def test_the_head_s_judgement_is_the_result_mutants_witness_reads(self):
        # It is handed over before `grade.run_gates` baselines it: no baseline may ever change it.
        self.assertNotIn("mutants", baselines.CHECKS)
        later = graph_later.Later(SimpleNamespace(work=str(self.tmp), status={"mutants": "PASS"},
                                                  args=SimpleNamespace(baselines=None)), None)
        result = GateResult("mutants", [], {"modules": {}, "approvals_used": []})
        later.judged["mutants"] = (result, None, {})
        self.assertEqual(Path(later.head_document()).read_bytes(), result.to_json_bytes())
        # through the baseline step, as `grade.run_gates` writes the file the in-process step reads
        baselined = GateResult("mutants", [finding("x")], {"modules": {}, "approvals_used": [], "baseline": {}})
        with mock.patch.object(graph_later.baselines, "apply", lambda g, given: baselined if given is result else None):
            self.assertEqual(Path(later.head_document()).read_bytes(), baselined.to_json_bytes())
        later.g.status = {}
        self.assertIsNone(later.head_document())


class Batch(TempDirTestCase):
    def later(self, steps, status=None):
        g = SimpleNamespace(tree="/tree", work=str(self.tmp), status=status or {"toolchain": "PASS"}, selected=None,
                            graph=None)
        stages = SimpleNamespace(judges=None, builds=None, e2=lambda grading: None)
        later = graph_later.Later(g, stages)
        g.graph = later
        built = []
        later._judge = lambda judges, builds, gates: built.append(list(gates)) or later.judged.update(
            {gate: (GateResult(gate, [], {}), None, {}) for gate in gates})
        gates = [(gate, steps.get(gate, lambda grading: None)) for gate in graph_later.GATES]
        return later, g, built, mock.patch.object(graph_later.grade_pipeline, "GATES", gates)

    def judged(self, gate, module=mutants_judge):
        return lambda g: grade_judge.run(g, module, {role: None for role in module.ROLES}, gate=gate)

    def test_one_build_judges_every_later_gate_when_no_witness_tree_is_built(self):
        state = grade_witness.State([], None, [], None, False)

        def witness(g):
            setattr(g, grade_witness.STATE_ATTR, state)
            return self.judged("witness-tests")(g)
        steps = {gate: self.judged(gate) for gate in ("fuzz", "mutants")}
        steps["witness-tests"] = witness
        later, g, built, patched = self.later(steps)
        recorded = []
        with patched, mock.patch.object(grade_witness, "_mutants", lambda grading, st: recorded.append(st) or
                                        self.judged("mutants-witness")(grading)):
            later.step("fuzz")(g)
        self.assertEqual(built, [["fuzz", "mutants", "witness-tests", "mutants-witness"]])
        self.assertEqual(recorded, [state])
        self.assertEqual(later.recorded["mutants-witness"].after, {"head": "mutants"})
        self.assertIsNone(later.recorded["mutants-witness"].roles["head"])
        self.assertIsNone(later.step("sim")(g))                 # its step said NOT_RUN
        self.assertIsNone(later.step("mutants-witness")(g))     # gated at its turn: witness-tests has no PASS
        g.status["witness-tests"] = "PASS"
        self.assertEqual(later.step("mutants-witness")(g).gate, "mutants-witness")
        self.assertEqual(len(built), 1)

    def test_a_witness_tree_build_is_never_planned_in_the_batch(self):
        def witness(g):
            setattr(g, grade_witness.STATE_ATTR, grade_witness.State(["//a:a"], None, [], None, False))
            g.graph.building()
            return self.judged("witness-tests")(g)
        later, g, built, patched = self.later({"mutants": self.judged("mutants"), "witness-tests": witness})
        with patched, mock.patch.object(grade_witness, "_mutants", lambda grading, st: self.judged("mutants-witness")(grading)):
            later.step("fuzz")(g)
            self.assertEqual(built, [["mutants"]])
            self.assertNotIn("witness-tests", later.outcomes)
            later.step("witness-tests")(g)
        self.assertEqual(built[1], ["witness-tests", "mutants-witness"])
        self.assertIsNone(later.recorded["mutants-witness"].after)

    def test_a_step_that_raises_raises_at_its_turn_and_a_judge_error_is_recorded(self):
        def broken(g):
            raise InternalError("policy")
        later, g, built, patched = self.later({"fuzz": broken, "sim": self.judged("sim")})
        with patched:
            with self.assertRaisesRegex(InternalError, "policy"):
                later.step("fuzz")(g)
            later.judged["sim"] = (None, "InternalError: judged", {})
            with self.assertRaises(graph_judges.Recorded) as raised:
                later.step("sim")(g)
        self.assertEqual(raised.exception.recorded, "InternalError: judged")


class WitnessBuild(TempDirTestCase):
    """`Later.witness_build` is `grade_build.plan_tree` of the witness tree, its builds answered by one build."""
    LABELS = ["root//a:a_results", "root//b:b_results"]

    def outcomes(self, labels, out_dir, codes):
        os.makedirs(out_dir)
        failed = codes[os.path.basename(out_dir)] != 0
        return [[label, "failed" if failed and label == labels[-1] else "built"] for label in labels]

    def run_of(self, name):
        name = "%s-%d" % (name, len(list(self.tmp.iterdir())))
        return grade_build.TreeRun(str(self.sub(name + "-tree")), str(self.sub(name + "-work")),
                                   test_results=str(self.tmp / (name + "-results")))

    def inprocess(self, codes, query):
        run = self.run_of("p")

        def run_buck(tree, argv, compiles=True):
            mode = argv[argv.index("--target-platforms") + 1].rpartition("_")[2]
            return codes[mode], "", "stderr of " + mode
        with mock.patch.object(grade_build, "result_targets", return_value=(query, [] if query else self.LABELS, "q")), \
                mock.patch.object(grade_build, "run_buck", run_buck), \
                mock.patch.object(grade_build, "action_counts", return_value=(2, 5)), \
                mock.patch.object(grade_build, "collect_outcomes",
                                  lambda tree, labels, report, out_dir: self.outcomes(labels, out_dir, codes)):
            status, driver = grade_build.plan_tree(run, False)
        return status, driver, sorted(run.built)

    def graph(self, codes, query):
        run = self.run_of("g")
        g = SimpleNamespace(tree="/head", work=str(self.tmp), args=SimpleNamespace(uncached=False))
        later = graph_later.Later(g, SimpleNamespace(flags_of=lambda tree: []))
        built = []

        def answer(builds, request):
            mode = request.platform.rpartition("_")[2]
            return graph_evidence.Answer({}, codes[mode], "stderr of " + mode, "", 2, 5)
        with mock.patch.object(graph_later.grade_context, "kill_daemon", return_value=[]), \
                mock.patch.object(graph_later.grade_context, "require_stopped"), \
                mock.patch.object(graph_later.grade_build, "result_targets",
                                  return_value=(query, [] if query else self.LABELS, "q")), \
                mock.patch.object(graph_later.Later, "_witness_modules", return_value=[]), \
                mock.patch.object(graph_evidence.Builds, "build", lambda builds, requests: built.append(requests)), \
                mock.patch.object(graph_evidence.Builds, "answer", answer), \
                mock.patch.object(graph_later.grade_build, "collect_outcomes_from",
                                  lambda tree, labels, results, out_dir: self.outcomes(labels, out_dir, codes)):
            status, driver = later.witness_build(run, False)
        return status, driver, sorted(run.built), built

    def test_the_witness_build_reports_and_marks_what_plan_tree_does(self):
        cases = {"clean": ({"release": 0, "san": 0}, 0), "a failed mode": ({"release": 0, "san": 3}, 0),
                 "a failed query": ({"release": 0, "san": 0}, 1)}
        for name, (codes, query) in cases.items():
            with self.subTest(case=name):
                status, driver, built = self.inprocess(codes, query)
                got, got_driver, got_built, builds = self.graph(codes, query)
                self.assertEqual(got, status)
                self.assertEqual(got_driver, driver)
                self.assertEqual(got_built, built)
                if not query:
                    self.assertEqual(len(builds), 1)
                    self.assertEqual(sorted(r.platform for r in builds[0]), ["linux_release", "linux_san"])
        self.assertEqual(self.inprocess({"release": 0, "san": 3}, 0)[2], ["release"])


class PerfPackage(TempDirTestCase):
    def test_gate_perf_is_present_when_and_only_when_the_in_process_grade_has_it(self):
        later = graph_later.Later(SimpleNamespace(tree="/tree"), None)
        with mock.patch.object(graph_later.grade_packages, "exists", return_value=True):
            later.perf_write("/tree", ["t"])            # perf's step
            self.assertTrue(later.perf_present)
            later.perf_remove("/tree")                   # perf's `finally`
            self.assertFalse(later.perf_present)
            later.perf_write("/tree", ["t"])            # mutants' read_plan: the layout witness-tests reads has it
            self.assertTrue(later.perf_present)
            with self.assertRaisesRegex(InternalError, "exists in the grading tree"):
                later.perf_write("/tree", ["t"])
        later.perf_present, later.perf_error = False, InternalError("the product has a directory gate-perf")
        with self.assertRaisesRegex(InternalError, "directory gate-perf"):
            later.perf_write("/tree", ["t"])

    def test_the_perf_step_writes_and_removes_through_the_graph_engine(self):
        events = []
        graph = SimpleNamespace(perf_write=lambda tree, targets: events.append("write"),
                                perf_remove=lambda tree: events.append("remove"),
                                answer=lambda gate: ({}, 0, "", 0, 0))
        g = SimpleNamespace(tree="/tree", work=str(self.tmp), graph=graph, status=dict.fromkeys(perf_gate.REQUIRED, "PASS"),
                            perf=None, args=SimpleNamespace(task="t"))
        targets = [SimpleNamespace(label="//gate-perf:x_perf")]
        with mock.patch.object(perf_gate.perf_policy, "load", return_value=targets), \
                mock.patch.object(perf_gate.role_judge, "is_test_author", return_value=False), \
                mock.patch.object(perf_gate.grade_policy, "policy_path", return_value="p"), \
                mock.patch.object(perf_gate.grade_packages, "label", lambda text, tree: text), \
                mock.patch.object(perf_gate.grade_judge, "run", return_value="judged"), \
                mock.patch.object(perf_gate.perf_package, "write", side_effect=AssertionError("written in process")):
            self.assertEqual(perf_gate.perf_gate(g), "judged")
        self.assertEqual(events, ["write", "remove"])


class Closures(TempDirTestCase):
    def test_every_judge_has_a_closure_and_every_gate_a_judge(self):
        from rigor_lib import judge_cmd
        modules = {module.__name__.rpartition(".")[2] for module in judge_cmd.BY_GATE.values()}
        self.assertEqual(modules, set(graph_judges.CLOSURES))
        self.assertEqual(graph_engine.STAGED, tuple(gate for gate, _ in graph_engine.grade_pipeline.GATES))
        self.assertEqual(set(graph_engine.STAGED) - set(graph_engine.FIRST) - set(graph_engine.DRIVER),
                         set(graph_later.GATES))
