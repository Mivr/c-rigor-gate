"""Tests for tools/affected_canaries.py (#351): the canaries a change can affect, fail closed, and the real map."""

import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from rigor_lib import baselines

ROOT = Path(__file__).resolve().parent.parent.parent
TOOL = ROOT / "tools" / "affected_canaries.py"
VALIDATE = ROOT / "tools" / "validate.sh"

spec = importlib.util.spec_from_file_location("affected_canaries", TOOL)
sel = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sel)

SELFTEST_RULES = """
[[rule]]
glob = "canaries/**"
selftests = ["canaries"]
[[rule]]
glob = "a/**"
selftests = ["canaries", "grade"]
[[rule]]
glob = "b/**"
selftests = ["grade"]
[[rule]]
glob = "c/**"
selftests = ["all"]
"""

MUTATION_GATES = frozenset({"mutants", "mutants-witness", "witness-tests"})

PACK = {
    "ctrl": {"control": True},
    "smoky": {"fail": {"g9": ["r"]}},
    "one": {"fail": {"g1": ["r"]}},
    "two": {"fail": {"g2": ["r"]}, "not_run": ["g1"]},
    "three": {"fail": {"g3": ["r"]}, "contains": {"g1": "text"}},
    "four": {"fail": {"g4": ["r"]}},
}


def scratch_file(text, suffix):
    with tempfile.NamedTemporaryFile("w", suffix=suffix, dir=os.environ.get("TMPDIR", "/var/tmp"), delete=False) as f:
        f.write(text)
    return f.name


def selftest_rules():
    path = scratch_file(SELFTEST_RULES, ".toml")
    try:
        return sel.affected.load_rules(path)
    finally:
        os.unlink(path)


def map_from(text):
    path = scratch_file(text, ".toml")
    try:
        return sel.load_map(path)
    finally:
        os.unlink(path)


def synthetic_map():
    rules = [sel.map_rule({"glob": "a/x*", "gates": ["g1"]}), sel.map_rule({"glob": "a/w", "gates": ["all"]})]
    return sel.CanaryMap(("smoky",), rules)


class SyntheticSelectTests(unittest.TestCase):
    def setUp(self):
        self.rules = selftest_rules()
        self.map = synthetic_map()

    def pick(self, *paths):
        return sel.select(paths, self.rules, self.map, PACK)

    def test_controls_and_smoke_always_run(self):
        self.assertEqual(self.pick(), {"ctrl": "control", "smoky": "smoke"})

    def test_a_gate_rule_selects_canaries_naming_the_gate_in_fail_not_run_or_contains(self):
        self.assertEqual(set(self.pick("a/x1")), {"ctrl", "smoky", "one", "two", "three"})

    def test_a_path_affected_maps_to_canaries_but_no_canary_rule_maps_selects_the_whole_pack(self):
        chosen = self.pick("a/unmapped")
        self.assertEqual(set(chosen), set(PACK))
        self.assertIn("fail closed", chosen["four"])

    def test_a_canary_rule_naming_all_selects_the_whole_pack(self):
        self.assertEqual(set(self.pick("a/w")), set(PACK))

    def test_a_path_without_the_pack_in_affected_adds_nothing(self):
        self.assertEqual(set(self.pick("b/q")), {"ctrl", "smoky"})

    def test_a_path_affected_maps_to_all_selects_the_whole_pack(self):
        chosen = self.pick("c/q")
        self.assertEqual(set(chosen), set(PACK))
        self.assertIn("selects all", chosen["four"])

    def test_a_path_no_affected_rule_maps_selects_the_whole_pack(self):
        chosen = self.pick("zz/q")
        self.assertEqual(set(chosen), set(PACK))
        self.assertIn("fail closed", chosen["four"])

    def test_a_canary_own_files_select_that_canary(self):
        self.assertEqual(set(self.pick("canaries/four/edit.sh")), {"ctrl", "smoky", "four"})

    def test_a_shared_pack_file_selects_the_whole_pack(self):
        self.assertEqual(set(self.pick("canaries/_base/product/x.c")), set(PACK))

    def test_the_first_path_that_selects_a_canary_is_its_reason(self):
        chosen = self.pick("a/x1", "c/q")
        self.assertIn("gates g1", chosen["one"])
        self.assertIn("c/q", chosen["four"])


class CheckTests(unittest.TestCase):
    def test_a_canary_without_a_gate_that_does_not_always_run_is_a_problem(self):
        pack = dict(PACK, bare={"verify": {}})
        self.assertEqual(sel.gateless(pack, synthetic_map()),
                         ["canary bare names no gate and is neither control nor smoke"])
        self.assertEqual(sel.gateless(pack, sel.CanaryMap(("bare", "smoky"), [])), [])

    def test_an_unknown_gate_in_a_canary_or_a_rule_is_a_problem(self):
        gates = ["g1", "g2", "g3", "g4"]
        self.assertEqual(sel.unnamed_gates(PACK, synthetic_map(), gates), ["canary smoky names gate g9"])
        bad = sel.CanaryMap((), [sel.map_rule({"glob": "q", "gates": ["nope"]})])
        self.assertEqual(sel.unnamed_gates({}, bad, gates), ["rule q names gate nope"])

    def test_an_unknown_smoke_canary_is_a_problem(self):
        self.assertEqual(sel.unknown_smoke(PACK, sel.CanaryMap(("gone",), [])), ["smoke canary gone does not exist"])

    def test_bad_map_entries_are_errors(self):
        for text in ('[[rule]]\nglob = "a"\n', '[[rule]]\nglob = "a"\ngates = []\n', 'other = 1\n',
                     '[[rule]]\nglob = "a"\ngates = ["g"]\nselftests = []\n'):
            with self.assertRaises(ValueError, msg=text):
                map_from(text)

    def test_the_real_map_and_pack_agree(self):
        self.assertEqual(sel.problems(sel.load_pack(), sel.load_map(), sel.known_gates()), [])


class RealSelectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pack = sel.load_pack()
        cls.map = sel.load_map()
        cls.rules = sel.affected.load_rules()
        cls.always = set(sel.always(cls.map, cls.pack))

    def pick(self, *paths):
        return set(sel.select(paths, self.rules, self.map, self.pack))

    def naming(self, gate):
        return {cid for cid, expect in self.pack.items() if gate in sel.gates_of(expect)}

    def test_the_pack_is_the_canaries_and_the_always_set_is_controls_and_smoke(self):
        self.assertGreaterEqual(len(self.pack), 200)
        controls = {cid for cid, expect in self.pack.items() if expect.get("control")}
        self.assertTrue(controls)
        self.assertEqual(self.always, controls | set(self.map.smoke))

    def test_baselines_selects_the_baseline_canaries_controls_and_smoke_not_the_mutation_canaries(self):
        chosen = self.pick("gate/rigor_lib/baselines.py")
        baseline = {cid for cid in self.pack if cid.startswith("baseline-")}
        mutation = {cid for cid, expect in self.pack.items()
                    if expect.get("fail") and set(expect["fail"]) <= MUTATION_GATES}
        self.assertTrue(baseline and mutation)
        self.assertIn("weak-test", mutation)
        self.assertTrue(baseline | self.always <= chosen)
        self.assertEqual(chosen & mutation, set())
        self.assertEqual(chosen, self.always | self.naming("structure"))
        self.assertLess(len(chosen), len(self.pack))

    def test_a_change_under_rules_selects_the_whole_pack(self):
        self.assertEqual(self.pick("rules/c.bzl"), set(self.pack))

    def test_a_path_no_rule_maps_selects_the_whole_pack(self):
        self.assertEqual(self.pick("brand_new_dir/file.c"), set(self.pack))

    def test_every_path_affected_maps_to_all_selects_the_whole_pack(self):
        for path in ("toolchains/BUCK", "prelude/x.bzl", ".buckconfig", "tools/buck2", "gate/rigor",
                     "gate/rigor_lib/grade.py", "gate/rigor_lib/grade_build.py"):
            self.assertEqual(self.pick(path), set(self.pack), path)

    def test_shared_library_code_this_map_leaves_out_selects_the_whole_pack(self):
        for path in ("gate/rigor_lib/cscan.py", "gate/rigor_lib/facts_data.py", "gate/rigor_lib/findings.py",
                     "ctest/x.c", "rt/x.h", "canaries/_base/product/x.c", "canaries/_fuzz/x"):
            self.assertEqual(self.pick(path), set(self.pack), path)

    def test_the_runner_the_selection_and_validate_select_the_whole_pack(self):
        for path in ("canaries/runner.py", "selftest/canaries.sh", "tools/affected_canaries.py",
                     "tools/affected_canaries.toml", "tools/validate.sh"):
            self.assertEqual(self.pick(path), set(self.pack), path)

    def test_a_canary_own_files_select_it_and_the_always_set(self):
        self.assertEqual(self.pick("canaries/weak-test/edit.sh"), self.always | {"weak-test"})

    def test_a_decoupling_change_selects_the_decoupling_canaries(self):
        self.assertEqual(self.pick("gate/rigor_lib/decoupling_rules.py"), self.always | self.naming("decoupling"))

    def test_a_perf_judge_reaching_every_policy_parse_selects_the_whole_pack(self):
        self.assertEqual(self.pick("gate/rigor_lib/perf_judge.py"), set(self.pack))

    def test_the_selection_files_select_the_canaries_and_tripwires_in_affected(self):
        for path in ("tools/affected.py", "tools/affected.toml", "tools/affected_canaries.py",
                     "tools/affected_canaries.toml", "tools/validate.sh"):
            chosen = sel.affected.select([path], self.rules)[0]
            self.assertTrue({"canaries", "tripwires"} <= chosen, path)

    def test_every_check_baselines_can_tolerate_is_a_gate_its_rule_selects(self):
        rule = sel.affected.match_rule(self.map.rules, "gate/rigor_lib/baselines.py")
        self.assertIsNotNone(rule)
        self.assertNotIn(sel.WHOLE, rule[2])
        self.assertTrue(set(baselines.CHECKS) <= rule[2], "widen the baselines.py rule to %s" % sorted(baselines.CHECKS))

    def test_docs_and_unit_tests_select_only_the_always_set(self):
        self.assertEqual(self.pick("docs/canaries.md", "gate/tests/test_x.py"), self.always)


BASE_SELFTEST_MAP = """
[[rule]]
glob = "canaries/**"
selftests = ["canaries"]
[[rule]]
glob = "a/**"
selftests = ["canaries"]
[[rule]]
glob = "tools/**"
selftests = ["canaries"]
[[rule]]
glob = "selftest/**"
selftests = ["canaries"]
"""
BASE_CANARY_MAP = ('smoke = []\n[[rule]]\nglob = "a/x"\ngates = ["g1"]\n'
                   '[[rule]]\nglob = "tools/**"\ngates = ["g1"]\n[[rule]]\nglob = "selftest/**"\ngates = ["g1"]\n'
                   '[[rule]]\nglob = "canaries/runner.py"\ngates = ["g1"]\n')
NARROW_CANARY_MAP = 'smoke = []\n[[rule]]\nglob = "a/x"\ngates = ["g2"]\n'


class ScratchRepo:
    def __init__(self, directory):
        self.dir = directory

    def write(self, path, text):
        full = os.path.join(self.dir, path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w", encoding="utf-8") as handle:
            handle.write(text)

    def git(self, *args):
        done = subprocess.run(["git", "-C", self.dir, "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                               "-c", "commit.gpgsign=false"] + list(args), capture_output=True, text=True, timeout=60)
        if done.returncode != 0:
            raise AssertionError(done.stderr)
        return done.stdout.strip()

    def commit(self, files):
        for path, text in files.items():
            self.write(path, text)
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", "c")
        return self.git("rev-parse", "HEAD")


def pack_files():
    return {"gate/order.txt": "g1\ng2\n", "canaries/ctrl/expect.json": '{"control": true}',
            "canaries/one/expect.json": '{"fail": {"g1": []}}', "canaries/two/expect.json": '{"fail": {"g2": []}}',
            "a/x": "0\n"}


class BaseMapTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR", "/var/tmp"))
        self.addCleanup(scratch.cleanup)
        self.repo = ScratchRepo(scratch.name)
        self.repo.git("init", "-q", "-b", "main")
        files = dict(pack_files(), **{"tools/affected.toml": BASE_SELFTEST_MAP,
                                      "tools/affected_canaries.toml": BASE_CANARY_MAP})
        self.base = self.repo.commit(files)

    def plan(self, head):
        return set(sel.plan(self.repo.dir, self.base, head, sel.load_pack(self.repo.dir)))

    def test_the_base_map_narrows(self):
        self.assertEqual(self.plan(self.repo.commit({"a/x": "1\n"})), {"ctrl", "one"})

    def test_the_working_tree_map_is_not_read(self):
        head = self.repo.commit({"a/x": "1\n"})
        self.repo.write("tools/affected_canaries.toml", NARROW_CANARY_MAP)
        self.assertEqual(self.plan(head), {"ctrl", "one"})

    def test_narrowing_a_rule_in_the_head_map_does_not_narrow_the_plan(self):
        head = self.repo.commit({"a/x": "1\n", "tools/affected_canaries.toml": NARROW_CANARY_MAP})
        self.assertEqual(self.plan(head), {"ctrl", "one", "two"})

    def test_without_the_guard_the_head_map_still_does_not_decide(self):
        head = self.repo.commit({"a/x": "1\n", "tools/affected_canaries.toml": NARROW_CANARY_MAP})
        with mock.patch.object(sel, "GUARDED", ()):
            self.assertEqual(self.plan(head), {"ctrl", "one"})

    def test_a_change_to_any_selection_file_selects_the_whole_pack(self):
        for path in ("tools/affected.py", "tools/affected.toml", "tools/affected_canaries.py",
                     "tools/affected_canaries.toml", "tools/affected_new.py", "tools/validate.sh",
                     "canaries/runner.py", "selftest/canaries.sh"):
            head = self.repo.commit({path: "# %s\n" % path})
            self.assertEqual(self.plan(head), {"ctrl", "one", "two"}, path)
            self.repo.git("reset", "-q", "--hard", self.base)

    def test_a_selection_file_change_is_decided_before_any_map_is_read(self):
        self.base = self.repo.commit({"tools/affected_canaries.toml": "not toml ["})
        head = self.repo.commit({"tools/validate.sh": "#\n"})
        self.assertEqual(self.plan(head), {"ctrl", "one", "two"})

    def test_a_base_without_the_maps_selects_the_whole_pack(self):
        self.repo.git("rm", "-q", "tools/affected_canaries.toml")
        self.repo.git("commit", "-q", "-m", "no map")
        self.base = self.repo.git("rev-parse", "HEAD")
        reasons = sel.plan(self.repo.dir, self.base, self.repo.commit({"a/x": "2\n"}), sel.load_pack(self.repo.dir))
        self.assertEqual(set(reasons), {"ctrl", "one", "two"})
        self.assertIn("fail closed", reasons["two"])


class CliTests(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", "-B", str(TOOL)] + list(args), capture_output=True, text=True,
                              timeout=60)

    def test_same_commit_selects_the_always_set_in_pack_order(self):
        pack, canary_map = sel.load_pack(), sel.load_map()
        done = self.run_tool("HEAD", "HEAD")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(done.stdout.split(), [cid for cid in pack if cid in sel.always(canary_map, pack)])

    def test_why_lists_every_canary_with_run_or_skip(self):
        done = self.run_tool("--why", "HEAD", "HEAD")
        rows = [line.split("\t") for line in done.stdout.splitlines()]
        self.assertEqual([row[1] for row in rows], list(sel.load_pack()))
        self.assertEqual({row[0] for row in rows}, {"run", "skip"})
        self.assertTrue(all(len(row) == 3 and row[2] for row in rows))

    def test_check_passes_on_the_repository(self):
        done = self.run_tool("--check")
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)

    def test_usage_and_revision_errors(self):
        for args in (("onlyone",), ("--check", "HEAD"), ("--why", "--check"), ("no-such-rev", "HEAD")):
            self.assertEqual(self.run_tool(*args).returncode, 2, args)


VALIDATE_SELFTEST_MAP = BASE_SELFTEST_MAP + """
[[rule]]
glob = "gate/**"
selftests = ["canaries", "grade"]
"""
NARROW_SELFTEST_MAP = VALIDATE_SELFTEST_MAP.replace('selftests = ["canaries", "grade"]', "selftests = []").replace(
    'glob = "tools/**"\nselftests = ["canaries"]', 'glob = "tools/**"\nselftests = []')


class ValidateRun:
    def __init__(self, case):
        scratch = tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR", "/var/tmp"))
        case.addCleanup(scratch.cleanup)
        self.case, self.tmp = case, scratch.name
        self.repo = ScratchRepo(os.path.join(scratch.name, "repo"))
        os.makedirs(self.repo.dir)
        self.repo.git("init", "-q", "-b", "main")
        real = {"tools/%s" % name: (ROOT / "tools" / name).read_text()
                for name in ("affected.py", "affected_canaries.py", "validate.sh")}
        self.repo.commit(dict(pack_files(), **real, **{"tools/affected.toml": VALIDATE_SELFTEST_MAP,
                                                       "tools/affected_canaries.toml": BASE_CANARY_MAP}))
        self.repo.git("checkout", "-q", "-b", "pr")

    def dry_run(self):
        done = subprocess.run(["bash", os.path.join(self.repo.dir, "tools", "validate.sh"), "--dry-run", "HEAD"],
                              capture_output=True, text=True, timeout=120, env=dict(os.environ, TMPDIR=self.tmp))
        self.case.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        line = [l for l in done.stdout.splitlines() if l.startswith("selected:")][0]
        select_file = Path(self.tmp, "validate", "canaries.select")
        canaries = sorted(select_file.read_text().split()) if "canaries" in line.split() else []
        return set(line.split()[1:]), canaries


class ValidateTests(unittest.TestCase):
    def test_the_merge_base_tool_plans_not_the_working_tree_tool(self):
        run = ValidateRun(self)
        run.repo.commit({"a/x": "1\n"})
        run.repo.write("tools/affected_canaries.py", "print('run\\tctrl\\tforged')\n")
        self.assertEqual(run.dry_run()[1], ["ctrl", "one"])

    def test_a_head_that_narrows_affected_toml_still_runs_canaries_tripwires_and_the_whole_pack(self):
        run = ValidateRun(self)
        run.repo.commit({"gate/rigor_lib/verdict.py": "#\n", "tools/affected.toml": NARROW_SELFTEST_MAP})
        selftests, canaries = run.dry_run()
        self.assertTrue({"gate", "grade", "canaries", "tripwires"} <= selftests, selftests)
        self.assertEqual(canaries, ["ctrl", "one", "two"])

    def test_the_selftests_come_from_the_merge_base_map_not_the_working_tree(self):
        run = ValidateRun(self)
        run.repo.commit({"gate/rigor_lib/verdict.py": "#\n"})
        run.repo.write("tools/affected.toml", NARROW_SELFTEST_MAP)
        run.repo.write("tools/affected.py", "print('gate')\n")
        selftests, canaries = run.dry_run()
        self.assertTrue({"gate", "grade", "canaries", "tripwires"} <= selftests, selftests)
        self.assertEqual(canaries, ["ctrl", "one", "two"])

    def test_a_guarded_change_forces_canaries_and_tripwires_whatever_the_base_map_says(self):
        run = ValidateRun(self)
        run.repo.commit({"tools/affected_canaries.toml": NARROW_CANARY_MAP})
        base = run.repo.git("rev-parse", "main")
        run.repo.git("checkout", "-q", "main")
        run.repo.commit({"tools/affected.toml": NARROW_SELFTEST_MAP})
        run.repo.git("checkout", "-q", "pr")
        run.repo.git("merge", "-q", "--no-edit", "main")
        self.assertNotEqual(base, run.repo.git("rev-parse", "main"))
        selftests, canaries = run.dry_run()
        self.assertTrue({"canaries", "tripwires"} <= selftests, selftests)
        self.assertEqual(canaries, ["ctrl", "one", "two"])

    def test_the_fallback_list_is_every_selftest_affected_knows(self):
        text = VALIDATE.read_text()
        listed = text.split("ALL_SELFTESTS=(", 1)[1].split(")", 1)[0].split()
        self.assertEqual(listed, list(sel.affected.ALL))

    def test_full_dry_run_plans_every_canary_and_passes_the_selection_to_the_runner(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR", "/var/tmp")) as scratch:
            done = subprocess.run(["bash", str(VALIDATE), "--dry-run", "--full", "HEAD"], capture_output=True,
                                  text=True, timeout=120, env=dict(os.environ, TMPDIR=scratch))
            listed = Path(scratch, "validate", "canaries.select").read_text().split()
        total = len(sel.load_pack())
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("canaries: grading %d of %d, skipping 0" % (total, total), done.stdout)
        self.assertIn("--select %s" % Path(scratch, "validate", "canaries.select"), done.stdout)
        self.assertEqual(sorted(listed), sorted(sel.load_pack()))


if __name__ == "__main__":
    unittest.main()
