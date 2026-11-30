"""#35: shrink-only baselines (`gate/rigor_lib/baselines.py`, docs/baselines.md).

A product's `baselines/<check>.toml` lists the violations a check found when it landed. Listed ones are reported as
`baselined` (the verdict shows BASELINED), a new one fails, a listed one that is gone is `stale-baseline`, and an entry
that was not in every committed version of the file is `baseline-grew` unless a human-countersigned `ratchet` approval
covers it. The four acceptance cases are the classes `NewViolation`, `Stale`, `Growth` and `GreenControl`.
"""

import json
import os
import subprocess
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import baselines, grade, grade_pipeline, jsonio, verdict, verdict_inputs
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests.helpers import HumanSigner, Repo, Signer, TempDirTestCase, base_env, read_json, run_rigor

LONG = ("function-length", "//util:util", "util_long")
LONG_STATEMENTS = ("statement-count", "//util:util", "util_long")
OTHER = ("function-length", "//util:util", "util_other")
BASELINE = '[function-length]\n"//util:util" = ["util_long"]\n\n[statement-count]\n"//util:util" = ["util_long"]\n'
GROWN = '[function-length]\n"//util:util" = ["util_long", "util_other"]\n\n[statement-count]\n"//util:util" = ["util_long"]\n'


def violation(key, line=3):
    """A structure finding as the gate writes it (structure.function_findings)."""
    rule, module, function = key
    return finding(rule, value=90, limit=80, module=module, function=function, file="util/util.c", line=line, level="L2")


def rules(result):
    return sorted(f["rule"] for f in result.findings if f["severity"] == "error")


class FileFormat(TempDirTestCase):
    def test_render_and_parse_round_trip_and_the_bytes_are_stable(self):
        keys = {LONG, LONG_STATEMENTS, OTHER, ("file-length", "//core:core", "core/core.c")}
        text = baselines.render("structure", keys)
        self.assertEqual(baselines.parse("structure", text), keys)
        self.assertEqual(baselines.render("structure", set(reversed(sorted(keys)))), text)
        self.assertEqual(baselines.parse("structure", BASELINE), {LONG, LONG_STATEMENTS})
        self.assertIn('[function-length]\n"//util:util" = ["util_long", "util_other"]\n', text)

    def test_every_defect_is_an_internal_error(self):
        for check, text in (("decoupling", ""),                                   # not a check that can be baselined
                            ("structure", '[recursion]\n"//a:a" = ["f"]\n'),     # a rule that cannot be baselined
                            ("structure", 'function-length = ["f"]\n'),          # not a table
                            ("structure", '[function-length]\n"//a:a" = ["g", "f"]\n'),
                            ("structure", '[function-length]\n"//a:a" = ["f", "f"]\n'),
                            ("structure", '[function-length]\n"//a:a" = []\n'),
                            ("structure", '[function-length]\n"//a a" = ["f"]\n'),
                            ("structure", '[function-length]\n"//a:a" = ["f g"]\n'),
                            ("structure", '[function-length]\n"//a:a" = [1]\n'),
                            ("structure", 'this is = = not toml')):
            with self.subTest(text=text), self.assertRaises(InternalError):
                baselines.parse(check, text)

    def test_only_listed_rules_with_usable_fields_have_a_key(self):
        self.assertEqual(baselines.finding_key("structure", violation(LONG)), LONG)
        self.assertIsNone(baselines.finding_key("structure", finding("recursion", module="//a:a", function="f")))
        self.assertIsNone(baselines.finding_key("structure", dict(violation(LONG), severity="info")))
        self.assertIsNone(baselines.finding_key("structure", dict(violation(LONG), function="has space")))
        self.assertIsNone(baselines.finding_key("symbols", violation(LONG)))


class Judge(TempDirTestCase):
    """The judgement alone: listed, kept (the history), and the approval lookup."""

    def judge(self, found, listed=(LONG, LONG_STATEMENTS), kept=None, covering=lambda key: None):
        listed = frozenset(listed)
        out, counts, used = baselines.judge("structure", found, listed, listed if kept is None else frozenset(kept),
                                            covering)
        return GateResult("structure", out, {}), counts, used

    def test_listed_violations_are_info_baselined_and_the_gate_passes(self):
        result, counts, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS)])
        self.assertEqual(result.status, "PASS")
        self.assertEqual(sorted(f["entry"] for f in result.findings if f["rule"] == baselines.BASELINED),
                         ["function-length //util:util util_long", "statement-count //util:util util_long"])
        self.assertEqual(counts, {"listed": 2, "baselined": 2, "stale": 0, "grown": 0, "grown_approved": 0})

    def test_a_line_that_moved_is_still_the_same_entry(self):
        result, _, _ = self.judge([violation(LONG, line=300), violation(LONG_STATEMENTS, line=300)])
        self.assertEqual(result.status, "PASS")

    def test_one_entry_tolerates_one_violation_and_a_second_with_the_same_key_stays_an_error(self):
        twin = dict(violation(LONG, line=9), file="util/twin.c")
        result, counts, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), twin])
        self.assertEqual(rules(result), ["function-length"])
        self.assertIn(twin, result.findings)
        self.assertEqual(counts["baselined"], 2)

    def test_other_findings_pass_through_unchanged(self):
        other = finding("recursion", module="//util:util", function="f")
        result, _, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), other])
        self.assertIn(other, result.findings)
        self.assertEqual(rules(result), ["recursion"])


class NewViolation(Judge):
    """Acceptance: adding one new violation of a baselined check fails."""

    def test_a_violation_the_baseline_does_not_list_is_an_error_named_after_its_rule(self):
        result, _, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)])
        self.assertEqual(result.status, "FAIL")
        self.assertEqual(rules(result), ["function-length"])
        self.assertIn(violation(OTHER), result.findings)


class Stale(Judge):
    """Acceptance: a baseline entry whose violation was fixed fails with `stale-baseline`."""

    def test_a_listed_violation_that_is_gone_is_stale_baseline(self):
        result, counts, _ = self.judge([violation(LONG)])
        self.assertEqual(rules(result), [baselines.STALE])
        stale = [f for f in result.findings if f["rule"] == baselines.STALE]
        self.assertEqual(stale, [finding(baselines.STALE, check="structure",
                                         entry="statement-count //util:util util_long")])
        self.assertEqual(counts["stale"], 1)


class Growth(Judge):
    """Acceptance: a baseline that grows without a signed approval fails."""

    def test_an_entry_not_kept_by_the_history_is_baseline_grew(self):
        result, counts, used = self.judge([violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)],
                                          listed=(LONG, LONG_STATEMENTS, OTHER), kept=(LONG, LONG_STATEMENTS))
        self.assertEqual(rules(result), [baselines.GREW])
        self.assertEqual([f["entry"] for f in result.findings if f["rule"] == baselines.GREW],
                         ["function-length //util:util util_other"])
        self.assertEqual((counts["grown"], counts["grown_approved"], used), (1, 0, []))

    def test_an_approval_covering_exactly_that_entry_lets_it_grow(self):
        result, counts, used = self.judge([violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)],
                                          listed=(LONG, LONG_STATEMENTS, OTHER), kept=(LONG, LONG_STATEMENTS),
                                          covering=lambda key: "s" * 64 if key == OTHER else None)
        self.assertEqual(result.status, "PASS")
        self.assertEqual((counts["grown_approved"], used), (1, ["s" * 64]))


class GreenControl(Judge):
    """Acceptance: an unchanged product with its seeded baseline passes."""

    def test_the_seeded_baseline_of_an_unchanged_product_passes(self):
        found = [violation(LONG), violation(LONG_STATEMENTS)]
        seeded = baselines.parse("structure", baselines.render("structure", baselines.seed_keys(
            "structure", json.loads(GateResult("structure", found, {}).to_json_bytes()))))
        result, counts, _ = self.judge(found, listed=seeded)
        self.assertEqual((result.status, counts["stale"], counts["grown"]), ("PASS", 0, 0))


class GateRepo:
    """A gate repository holding products/p/baselines/structure.toml, committed version by version."""

    REL = "products/p/baselines/structure.toml"

    def __init__(self, root):
        self.repo = Repo(root)
        self.repo.write("products/p/product.toml", "name = 'p'\n")
        self.product_dir = os.path.join(str(root), "products", "p")

    def version(self, text):
        if text is None:
            self.repo.remove(self.REL)
        else:
            self.repo.write(self.REL, text)
        return self.repo.commit("baseline")

    def history(self):
        return baselines.history(self.product_dir, "structure.toml")


class History(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.gate = GateRepo(self.tmp / "gate")

    def test_the_seed_alone_is_kept(self):
        seed = self.gate.version(BASELINE)
        self.assertEqual(self.gate.history(), ([seed], {LONG, LONG_STATEMENTS}))

    def test_shrinking_keeps_the_rest_and_growing_back_is_not_kept(self):
        self.gate.version(BASELINE)
        self.gate.version('[function-length]\n"//util:util" = ["util_long"]\n')
        self.assertEqual(self.gate.history()[1], {LONG})
        self.gate.version(BASELINE)                      # the fixed entry comes back
        self.assertEqual(self.gate.history()[1], {LONG})

    def test_a_grown_version_does_not_widen_what_is_kept(self):
        self.gate.version(BASELINE)
        self.gate.version(GROWN)
        commits, kept = self.gate.history()
        self.assertEqual((len(commits), kept), (2, {LONG, LONG_STATEMENTS}))

    def test_growth_on_a_merged_branch_is_seen(self):
        self.gate.version(BASELINE)
        self.gate.repo.branch("side")
        self.gate.version(GROWN)
        self.gate.repo.git("checkout", "-q", "main")
        self.gate.repo.write("products/p/other.txt", "x\n")
        self.gate.repo.commit("other")
        self.gate.repo.git("-c", "user.name=t", "-c", "user.email=t@t", "merge", "-q", "--no-edit", "side")
        self.assertEqual(self.gate.history()[1], {LONG, LONG_STATEMENTS})

    def test_a_deleted_and_recreated_file_keeps_nothing(self):
        self.gate.version(BASELINE)
        self.gate.version(None)
        self.gate.version(BASELINE)
        self.assertEqual(self.gate.history()[1], frozenset())

    def test_an_untracked_file_or_a_directory_outside_git_keeps_nothing(self):
        self.gate.repo.write(GateRepo.REL, BASELINE)     # written, never committed
        self.assertEqual(self.gate.history(), ([], frozenset()))
        outside = self.sub("plain/products/p")
        self.assertEqual(baselines.history(str(outside), "structure.toml"), ([], frozenset()))

    def test_a_shallow_clone_is_an_internal_error(self):
        self.gate.version(BASELINE)
        self.gate.version('[function-length]\n"//util:util" = ["util_long"]\n')
        clone = self.tmp / "shallow"
        subprocess.run(["git", "clone", "-q", "--depth", "1", "file://%s" % self.gate.repo.root, str(clone)],
                       check=True, capture_output=True, env=base_env())
        with self.assertRaises(InternalError):
            baselines.history(str(clone / "products" / "p"), "structure.toml")

    def test_a_committed_version_that_does_not_parse_is_an_internal_error(self):
        self.gate.version('[function-length]\n"//util:util" = ["b", "a"]\n')
        self.gate.version(BASELINE)
        with self.assertRaises(InternalError):
            self.gate.history()


class Snapshot(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.gate = GateRepo(self.tmp / "gate")
        self.count = 0

    def snapshot(self):
        self.count += 1
        destination = str(self.tmp / ("snap%d" % self.count))
        return destination, baselines.snapshot(self.gate.product_dir, destination)

    def test_no_directory_is_none_and_nothing_is_written(self):
        destination, digest = self.snapshot()
        self.assertIsNone(digest)
        self.assertFalse(os.path.exists(destination))

    def test_the_copy_and_its_history_are_what_load_reads(self):
        self.gate.version(BASELINE)
        self.gate.repo.write(GateRepo.REL, GROWN)        # the working file grew, the history did not
        destination, digest = self.snapshot()
        self.assertRegex(digest, "^[0-9a-f]{64}$")
        self.assertEqual(Path(destination, "structure.toml").read_text(), GROWN)
        self.assertEqual(baselines.load(destination, "structure"), ({LONG, LONG_STATEMENTS, OTHER},
                                                                     {LONG, LONG_STATEMENTS}))
        self.assertIsNone(baselines.load(destination, "symbols"))
        self.gate.repo.write(GateRepo.REL, BASELINE)     # editing the original afterwards changes no copy
        self.assertEqual(Path(destination, "structure.toml").read_text(), GROWN)

    def test_the_digest_binds_the_file_and_its_history(self):
        self.gate.version(BASELINE)
        _, first = self.snapshot()
        self.assertEqual(self.snapshot()[1], first)
        self.gate.repo.write(GateRepo.REL, GROWN)
        _, edited = self.snapshot()
        self.gate.version(GROWN)                          # same file, longer history
        _, committed = self.snapshot()
        self.assertEqual(len({first, edited, committed}), 3)

    def test_a_stray_file_a_symlink_or_an_unknown_check_is_an_internal_error(self):
        self.gate.version(BASELINE)
        directory = Path(self.gate.product_dir, "baselines")
        for name, make in (("notes.txt", lambda p: p.write_text("x")),
                           ("symbols.toml", lambda p: p.write_text("")),
                           ("layering.toml", lambda p: os.symlink("structure.toml", p))):
            with self.subTest(name=name):
                make(directory / name)
                with self.assertRaises(InternalError):
                    self.snapshot()
                os.unlink(directory / name)

    def test_snapshot_inputs_binds_the_baselines_into_the_verdict_inputs(self):
        self.gate.version(BASELINE)
        task = self.tmp / "task.toml"
        task.write_text("id = 't'\n")
        args = SimpleNamespace(task=str(task), product=os.path.join(self.gate.product_dir, "product.toml"),
                               approvals=None)
        work = self.sub("work")
        hashes = verdict_inputs.snapshot_inputs(args, str(work))
        self.assertRegex(hashes["baselines_sha256"], "^[0-9a-f]{64}$")
        self.assertEqual(args.baselines, os.path.join(str(work), "inputs", "baselines"))
        self.assertEqual(baselines.load(args.baselines, "structure")[0], {LONG, LONG_STATEMENTS})
        self.assertIn("baselines_sha256", verdict_inputs.OPTIONAL_KEYS)
        os.unlink(os.path.join(self.gate.product_dir, "baselines", "structure.toml"))
        os.rmdir(os.path.join(self.gate.product_dir, "baselines"))
        args.product = os.path.join(self.gate.product_dir, "product.toml")
        again = self.sub("work2")
        self.assertIsNone(verdict_inputs.snapshot_inputs(args, str(again))["baselines_sha256"])
        self.assertIsNone(args.baselines)


class Grading(TempDirTestCase):
    """`baselines.apply` and `grade.run_gates` with a real snapshot, approvals and human signatures (#270)."""

    def setUp(self):
        super().setUp()
        self.gate = GateRepo(self.tmp / "gate")
        self.gate.version(BASELINE)
        self.gate.version(GROWN)                         # util_other grew in a later commit
        self.product = Repo(self.tmp / "product")
        self.product.write("a.txt", "1\n")
        self.first = self.product.commit("first")
        self.product.write("a.txt", "2\n")
        self.head = self.product.commit("second")
        self.agent = Signer(self.tmp / "agent", name="agent", principal="orchestrator")
        self.allowed = self.agent.write_allowed_signers(self.tmp / "allowed_signers")
        self.human = HumanSigner(self.tmp / "human", name="human", principal="owner")
        self.humans = self.human.write_human_signers(self.tmp / "human_signers")
        self.approvals = self.sub("approvals")
        self.snap = str(self.tmp / "snap")
        baselines.snapshot(self.gate.product_dir, self.snap)

    def grading(self):
        args = SimpleNamespace(baselines=self.snap, approvals=str(self.approvals), allowed_signers=str(self.allowed),
                               human_signers=str(self.humans))
        return SimpleNamespace(args=args, src=str(self.product.root), head=self.head, product=SimpleNamespace(name="p"),
                               results=str(self.sub("results")), status={}, selected=None)

    def approve(self, key, kind="ratchet"):
        scope = baselines.approval_scope("p", "structure", key)
        outcome = run_rigor(["approve", "--kind", kind, "--scope", scope, "--reason", "r", "--repo-sha", self.first,
                             "--key", self.agent.key, "--out", self.approvals])
        self.assertExit(outcome, 0)
        return Path(outcome.stdout.strip())

    def structure(self):
        return GateResult("structure", [violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)], {"x": 1})

    def test_growth_signed_only_by_the_agent_role_is_baseline_grew(self):
        self.approve(OTHER)
        result = baselines.apply(self.grading(), self.structure())
        self.assertEqual(rules(result), [baselines.GREW])
        self.assertNotIn("approvals_used", result.metadata)

    def test_growth_countersigned_by_a_listed_human_passes_and_the_approval_is_used(self):
        stem = self.approve(OTHER).name[:-len(".json")]
        self.human.countersign(self.approvals / (stem + ".json"))
        result = baselines.apply(self.grading(), self.structure())
        self.assertEqual(result.status, "PASS")
        self.assertEqual(result.metadata["approvals_used"], [stem])
        self.assertEqual(result.metadata["baseline"]["grown_approved"], 1)
        self.assertEqual(result.metadata["x"], 1)

    def test_an_approval_of_another_kind_or_scope_does_not_cover_growth(self):
        self.human.countersign(self.approve(OTHER, kind="suppression"))
        self.human.countersign(self.approve(LONG))
        self.assertEqual(rules(baselines.apply(self.grading(), self.structure())), [baselines.GREW])

    def test_a_gate_without_a_baseline_and_a_grade_without_baselines_are_untouched(self):
        other = GateResult("symbols", [finding("denied-symbol", symbol="getenv")], {})
        self.assertIs(baselines.apply(self.grading(), other), other)
        g = self.grading()
        g.args.baselines = None
        structure = self.structure()
        self.assertIs(baselines.apply(g, structure), structure)
        self.assertIsNone(baselines.apply(g, None))

    def test_run_gates_passes_every_gate_result_through_the_baseline(self):
        """No gate can bypass the helper: `grade.run_gates` applies it to whatever a step returns."""
        g = self.grading()
        self.human.countersign(self.approve(OTHER))
        steps = (("symbols", lambda _g: GateResult("symbols", [], {})), ("structure", lambda _g: self.structure()))
        with mock.patch.object(grade_pipeline, "GATES", steps):
            self.assertIsNone(grade.run_gates(g))
        document = read_json(os.path.join(g.results, "structure.json"))
        self.assertEqual(document["status"], "PASS")
        self.assertEqual(g.status, {"symbols": "PASS", "structure": "PASS"})
        self.assertEqual(sorted(f["rule"] for f in document["findings"]), [baselines.BASELINED] * 3)
        core = verdict.build_core(["symbols", "structure"], verdict.load_results(g.results, ["symbols", "structure"]))
        self.assertEqual([(e["id"], e["status"]) for e in core["gates"]],
                         [("symbols", "PASS"), ("structure", "BASELINED")])
        self.assertEqual(core["overall"], "PASS")

    def test_a_defect_in_the_snapshot_is_an_internal_error_of_that_gate(self):
        Path(self.snap, "structure.history.json").write_text("{}")
        with mock.patch.object(grade_pipeline, "GATES", (("structure", lambda _g: self.structure()),)):
            stopped = grade.run_gates(self.grading())
        self.assertIsInstance(stopped, InternalError)


class Verdict(TempDirTestCase):
    def test_baselined_counts_as_passed_and_fail_stays_fail(self):
        baselined = {"status": "PASS", "findings": [finding(baselines.BASELINED, "info", entry="e")]}
        failing = {"status": "FAIL", "findings": [finding(baselines.BASELINED, "info", entry="e"), finding("x")]}
        core = verdict.build_core(["a", "b"], {"a": baselined, "b": {"status": "PASS", "findings": []}})
        self.assertEqual([e["status"] for e in core["gates"]], ["BASELINED", "PASS"])
        self.assertEqual(core["overall"], "PASS")
        core = verdict.build_core(["a", "b"], {"a": baselined, "b": failing})
        self.assertEqual([e["status"] for e in core["gates"]], ["BASELINED", "FAIL"])
        self.assertEqual(core["overall"], "FAIL")


class SeedCommand(TempDirTestCase):
    def result(self, findings, gate="structure"):
        path = self.tmp / "structure.json"
        path.write_bytes(GateResult(gate, findings, {}).to_json_bytes())
        return path

    def test_seed_prints_every_violation_that_can_be_baselined(self):
        path = self.result([violation(LONG), violation(LONG_STATEMENTS), finding("recursion", module="//a:a")])
        outcome = run_rigor(["baseline", "seed", "--check", "structure", "--result", path])
        self.assertExit(outcome, 0)
        self.assertEqual(outcome.stdout, baselines.render("structure", {LONG, LONG_STATEMENTS}))
        self.assertEqual(baselines.parse("structure", outcome.stdout), {LONG, LONG_STATEMENTS})

    def test_seed_keeps_what_is_already_baselined_and_writes_out(self):
        listed = frozenset({LONG, LONG_STATEMENTS})
        found, _, _ = baselines.judge("structure", [violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)],
                                      listed, listed, lambda key: None)
        out = self.tmp / "structure.toml"
        outcome = run_rigor(["baseline", "seed", "--check", "structure", "--result", self.result(found), "--out", out])
        self.assertExit(outcome, 0)
        self.assertEqual(baselines.parse("structure", out.read_text()), {LONG, LONG_STATEMENTS, OTHER})

    def test_a_result_of_another_gate_or_an_unknown_check_is_exit_2(self):
        self.assertExit(run_rigor(["baseline", "seed", "--check", "structure", "--result",
                                   self.result([], gate="symbols")]), 2)
        self.assertExit(run_rigor(["baseline", "seed", "--check", "symbols", "--result",
                                   self.result([], gate="symbols")]), 2)
