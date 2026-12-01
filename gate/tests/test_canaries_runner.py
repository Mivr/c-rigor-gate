"""Tests for canaries/runner.py scheduling and the miss check (T025). The verdict logic is unchanged."""

import hashlib
import importlib.util
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
spec = importlib.util.spec_from_file_location("canary_runner", ROOT / "canaries" / "runner.py")
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


def outcome(canary_id, ok=True, pending=None):
    return {"id": canary_id, "ok": ok, "pending": pending}


class ScheduleCase(unittest.TestCase):
    def test_every_canary_once_control_and_uncached_first(self):
        ids = runner.list_ids()
        first, slow, rest = runner.schedule(ids, runner.UNCACHED_DEFAULT)
        self.assertEqual(sorted(first + slow + rest), sorted(ids))
        controls = [i for i in ids if runner.load_expect(i).get("control")]
        self.assertTrue(controls)
        self.assertEqual(sorted(first), sorted(controls))
        self.assertNotIn(runner.UNCACHED_DEFAULT, first)
        self.assertEqual(slow, [runner.UNCACHED_DEFAULT])

    def test_rest_is_longest_first(self):
        _, _, rest = runner.schedule(runner.list_ids(), runner.UNCACHED_DEFAULT)
        costs = [runner.cost(i) for i in rest]
        self.assertEqual(costs, sorted(costs, reverse=True))

    def test_uncached_not_selected_is_not_forced_in(self):
        first, slow, rest = runner.schedule(["nolint", "inline-asm"], runner.UNCACHED_DEFAULT)
        self.assertEqual((first, slow, sorted(rest)), ([], [], ["inline-asm", "nolint"]))


class SelectionCase(unittest.TestCase):
    def listed(self, *ids):
        with tempfile.NamedTemporaryFile("w", dir=os.environ.get("TMPDIR", "/var/tmp"), delete=False) as handle:
            handle.write("\n".join(ids) + "\n")
        self.addCleanup(os.unlink, handle.name)
        return handle.name

    def test_a_selection_is_read_in_pack_order(self):
        ids = runner.list_ids()
        controls = [i for i in ids if runner.load_expect(i).get("control")]
        chosen = runner.read_selection(self.listed("nolint", *controls), ids)
        self.assertEqual(chosen, [i for i in ids if i in set(controls) | {"nolint"}])

    def test_a_selection_without_every_control_is_refused(self):
        ids = runner.list_ids()
        controls = [i for i in ids if runner.load_expect(i).get("control")]
        with self.assertRaises(ValueError) as caught:
            runner.read_selection(self.listed("nolint", *controls[1:]), ids)
        self.assertIn(controls[0], str(caught.exception))

    def test_an_unknown_id_in_a_selection_is_refused(self):
        with self.assertRaises(ValueError):
            runner.read_selection(self.listed("control", "no-such-canary"), ["control"])

    def test_the_selection_line_names_counts_and_a_skipped_uncached_canary(self):
        line = runner.selection_line(["control", "nolint"], ["control", "nolint", "weak-test"], "weak-test", "x")
        self.assertEqual(line, "SELECTION: grading 2 of 3 canaries (x), skipping 1; uncached: none (weak-test is not "
                               "selected)")
        self.assertTrue(runner.selection_line(["weak-test"], ["weak-test"], "weak-test", "x").endswith("uncached: weak-test"))

    def test_only_and_select_exclude_each_other(self):
        done = subprocess.run(["python3", "-I", "-B", str(ROOT / "canaries" / "runner.py"), "--only", "control",
                               "--select", "/dev/null"], capture_output=True, text=True, timeout=60)
        self.assertEqual(done.returncode, 2)
        self.assertIn("exclude each other", done.stderr)


class WitnessCase(unittest.TestCase):
    def test_own_bundle_else_shared_base_bundle(self):
        base = str(ROOT / "canaries" / "_base" / "witness")
        self.assertEqual(runner.witness_dir("control"), base)
        self.assertEqual(runner.witness_dir("witness-missing"), str(ROOT / "canaries" / "witness-missing" / "witness"))

    def test_every_bundle_is_a_manifest_and_files(self):
        for canary_id in runner.list_ids() + ["_base"]:
            bundle = Path(runner.witness_dir(canary_id)) if canary_id != "_base" else ROOT / "canaries" / "_base" / "witness"
            self.assertEqual(sorted(p.name for p in bundle.iterdir()), ["files", "witness.toml"], canary_id)


class ApprovalsCase(unittest.TestCase):
    """#343: a canary with its own `approvals/` is graded with `--approvals`; every other canary without."""

    def command(self, canary_id):
        return runner.grade_command(canary_id, "repo", "base", "head", "task.toml", "work", "grade")

    def test_own_approvals_else_none(self):
        own = str(ROOT / "canaries" / "baseline-two-versions" / "approvals")
        self.assertEqual(runner.approvals_dir("baseline-two-versions"), own)
        self.assertIsNone(runner.approvals_dir("control"))
        self.assertEqual(self.command("baseline-two-versions")[-2:], ["--approvals", own])
        self.assertNotIn("--approvals", self.command("control"))

    def test_canary_approvals_are_named_by_their_bytes_and_never_signed(self):
        for canary_id in runner.list_ids():
            folder = runner.approvals_dir(canary_id)
            for path in Path(folder).iterdir() if folder else ():
                self.assertEqual(path.name, hashlib.sha256(path.read_bytes()).hexdigest() + ".json", canary_id)


class MissCase(unittest.TestCase):
    def test_errored_and_absent_are_misses_pending_is_not(self):
        outcomes = [outcome("a"), outcome("b", ok=False), outcome("c", ok=False, pending="T1")]
        self.assertEqual(runner.misses(outcomes, ["a", "b", "c", "d"]), ["b", "d"])

    def test_all_ok_is_clean(self):
        self.assertEqual(runner.misses([outcome("a"), outcome("b")], ["a", "b"]), [])


class CoverageCase(unittest.TestCase):
    """T073: grader-integrity gates are exempt from the coverage pre-check; every other gate is not."""

    def test_a_gate_outside_the_set_still_fails_the_pre_check(self):
        self.assertEqual(runner.uncovered(["build", "toolchain"], []), ["build"])
        self.assertEqual(runner.uncovered(["build"], [{"fail": {"build": ["build-failed"]}}]), [])
        pending = {"fail": {"build": ["build-failed"]}, "pending": "T999"}
        self.assertEqual(runner.uncovered(["build"], [pending, {"control": True}]), ["build"])

    def test_the_exempt_set_is_exactly_toolchain_and_names_real_gates(self):
        self.assertEqual(runner.GRADER_INTEGRITY_GATES, frozenset({"toolchain"}))
        order = (ROOT / "gate" / "order.txt").read_text().split()
        self.assertTrue(runner.GRADER_INTEGRITY_GATES <= set(order))

    def test_the_pack_covers_every_other_gate(self):
        self.assertEqual(runner.check_coverage(runner.list_ids()), [])


class LeakCase(unittest.TestCase):
    def test_process_in_tree_is_found_and_outside_is_not(self):
        with tempfile.TemporaryDirectory() as tree, tempfile.TemporaryDirectory() as other:
            inside = subprocess.Popen(["sleep", "30"], cwd=os.path.join(tree))
            outside = subprocess.Popen(["sleep", "30"], cwd=other)
            try:
                found = runner.find_daemons(tree)
                self.assertEqual([pid for pid, _ in found], [inside.pid])
                self.assertEqual(runner.find_daemons(os.path.join(tree, "nothing")), [])
            finally:
                inside.kill()
                outside.kill()
                inside.wait()
                outside.wait()
            self.assertEqual(runner.find_daemons(tree), [])

    def test_leak_fails_the_canary_even_when_the_verdict_is_right(self):
        with tempfile.TemporaryDirectory() as work:
            verdict = os.path.join(work, "verdict.json")
            with open(verdict, "w", encoding="utf-8") as handle:
                handle.write('{"core": {"overall": "PASS", "gates": []}}')
            expect = {"control": True}
            clean = runner.judge(expect, 0, os.path.join(work, "grade"), verdict, work)
            self.assertTrue(clean["ok"], clean)
            daemon = subprocess.Popen(["sleep", "30"], cwd=work)
            try:
                leaked = runner.judge(expect, 0, os.path.join(work, "grade"), verdict, work)
            finally:
                daemon.kill()
                daemon.wait()
            self.assertFalse(leaked["ok"])
            self.assertIn("still running", leaked["why"][0])
            self.assertIn(str(daemon.pid), leaked["why"][0])

    def test_leak_is_reported_without_a_verdict_too(self):
        with tempfile.TemporaryDirectory() as work:
            daemon = subprocess.Popen(["sleep", "30"], cwd=work)
            try:
                result = runner.judge({"control": True}, 1, work, os.path.join(work, "none.json"), work)
            finally:
                daemon.kill()
                daemon.wait()
            self.assertEqual(result["why"][0], "no verdict.json")
            self.assertIn("still running", result["why"][1])


if __name__ == "__main__":
    unittest.main()
