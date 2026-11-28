#!/usr/bin/env python3
"""Unit tests of mutate/schema/schema_run.py `kill-group` (T142): the stop at the first failed check, the chain from
one test group to the next, what the state says. No binary is started: `run_test` is replaced. stdlib only.

    python3 -I -B selftest/mutate_schema/unit_test.py
"""

import importlib.util
import os
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


runner = load(ROOT / "mutate" / "schema" / "schema_run.py", "schema_run_under_test")
tool = load(ROOT / "mutate" / "tool.py", "mutate_tool_for_schema_run")

PASS = {"rc": 0, "timed_out": False, "results": '{"asserts":1,"id":"t/a","reason":"","status":"pass"}\n'}
FAIL = {"rc": 1, "timed_out": False,
        "results": '{"asserts":1,"id":"t/a","reason":"0 of 0 checks failed; first: (not stored)","status":"fail"}\n'}
CRASH = {"rc": 1, "timed_out": False, "results": '{"asserts":1,"id":"t/a","reason":"killed by signal #","status":"fail"}\n'}
LIMIT = {"rc": -9, "timed_out": True, "results": None}
UNREACHED = {"unreached": True}


class KillGroupTest(unittest.TestCase):
    def group(self, plan, mutants, tests, prior=None, stop="assert", index=None, reach=None):
        """Run kill_group with PLAN = {test: {id: run}} in place of the binaries; returns (out, the starts made).
        REACH = {test: indices its reach run executed} (default: every index)."""
        starts = []

        def fake(_tool, binary, wanted):
            starts.append((binary, [mid for _, mid in wanted]))
            return {mid: plan[binary][mid] for _, mid in wanted}, PASS, {"binary_wall_ms": 1, "runs": {}}

        saved, runner.run_test = runner.run_test, fake
        try:
            index = index if index is not None else {mid: n for n, mid in enumerate(mutants, 1)}
            every = set(index.values())
            out, _ = runner.kill_group(tool, stop, mutants, index, [(t, t, (reach or {}).get(t, every)) for t in tests],
                                       prior or {})
        finally:
            runner.run_test = saved
        return out, starts

    def test_a_failed_check_stops_the_later_tests_of_that_mutant_only(self):
        plan = {"t1": {"a": PASS, "b": FAIL}, "t2": {"a": FAIL}, "t3": {}}
        out, starts = self.group(plan, ["a", "b"], ["t1", "t2", "t3"])
        self.assertEqual(out["runs"]["a"], {"t1": PASS, "t2": FAIL, "t3": {"killed_by": "t2"}})
        self.assertEqual(out["runs"]["b"], {"t1": FAIL, "t2": {"killed_by": "t1"}, "t3": {"killed_by": "t1"}})
        self.assertEqual((out["killed"], out["state"]), ({"a": "t2", "b": "t1"}, {"a": "assert", "b": "assert"}))
        # t2 is started for `a` alone, and t3, which no open mutant needs, is not started: no baseline of it
        self.assertEqual(starts, [("t1", ["a", "b"]), ("t2", ["a"])])
        self.assertEqual(sorted(out["baseline"]), ["t1", "t2"])

    def test_a_crash_or_a_run_stopped_at_a_limit_does_not_stop(self):
        plan = {"t1": {"a": CRASH, "b": LIMIT}, "t2": {"a": PASS, "b": FAIL}}
        out, starts = self.group(plan, ["a", "b"], ["t1", "t2"])
        self.assertEqual(starts, [("t1", ["a", "b"]), ("t2", ["a", "b"])])
        self.assertEqual((out["killed"], out["state"]), ({"b": "t2"}, {"a": "crash", "b": "assert"}))
        out, _ = self.group({"t1": {"a": LIMIT}, "t2": {"a": PASS}}, ["a"], ["t1", "t2"])
        self.assertEqual((out["killed"], out["state"]), ({}, {"a": "limit"}))

    def test_a_run_stopped_at_a_limit_hands_the_mutant_to_the_v1_path_when_asked(self):
        plan = {"t1": {"a": LIMIT, "b": CRASH}, "t2": {"b": PASS}, "t3": {"b": FAIL}}
        starts = []
        saved, runner.run_test = runner.run_test, lambda _t, binary, wanted: (
            starts.append((binary, [m for _, m in wanted])) or {m: plan[binary][m] for _, m in wanted}, PASS, {})
        try:
            tests = [(t, t, {1, 2}) for t in ("t1", "t2", "t3")]
            out, _ = runner.kill_group(tool, "assert", ["a", "b"], {"a": 1, "b": 2}, tests, {}, hand_over=True)
            later, _ = runner.kill_group(tool, "assert", ["a", "b"], {"a": 1, "b": 2}, [("t4", "t4", {1, 2})], out, hand_over=True)
        finally:
            runner.run_test = saved
        self.assertEqual(out["runs"]["a"], {"t1": LIMIT, "t2": {"left_to_v1": "t1"}, "t3": {"left_to_v1": "t1"}})
        self.assertEqual((out["handed"], out["killed"], out["state"]), ({"a": "t1"}, {"b": "t3"}, {"a": "limit", "b": "assert"}))
        self.assertEqual(starts, [("t1", ["a", "b"]), ("t2", ["b"]), ("t3", ["b"])])   # a crash does not hand over
        self.assertEqual(later["runs"], {"a": {"t4": {"left_to_v1": "t1"}}, "b": {"t4": {"killed_by": "t3"}}})
        # not asked (the default): the limit of every test is paid, because the schema's runs then decide the class
        out, starts = self.group({"t1": {"a": LIMIT}, "t2": {"a": LIMIT}}, ["a"], ["t1", "t2"])
        self.assertEqual((out["runs"]["a"]["t2"], out["handed"], len(starts)), (LIMIT, {}, 2))

    def test_a_limit_stop_is_final_when_asked(self):
        # T143: after a limit the mutant is not run again, in this group nor the next; a crash does not stop it
        plan = {"t1": {"a": LIMIT, "b": CRASH, "c": PASS}, "t2": {"b": LIMIT, "c": PASS}, "t3": {"c": LIMIT}}
        starts = []
        saved, runner.run_test = runner.run_test, lambda _t, binary, wanted: (
            starts.append((binary, [m for _, m in wanted])) or {m: plan[binary][m] for _, m in wanted}, PASS, {})
        try:
            tests = [(t, t, {1, 2, 3}) for t in ("t1", "t2", "t3")]
            out, _ = runner.kill_group(tool, "assert", ["a", "b", "c"], {"a": 1, "b": 2, "c": 3}, tests, {}, final=True)
            later, _ = runner.kill_group(tool, "assert", ["a", "b", "c"], {"a": 1, "b": 2, "c": 3},
                                         [("t4", "t4", {1, 2, 3})], out, final=True)
            with self.assertRaises(SystemExit):
                runner.kill_group(tool, "assert", ["a"], {"a": 1}, tests, {}, hand_over=True, final=True)
        finally:
            runner.run_test = saved
        self.assertEqual(starts, [("t1", ["a", "b", "c"]), ("t2", ["b", "c"]), ("t3", ["c"])])
        self.assertEqual(out["runs"]["a"], {"t1": LIMIT, "t2": {"limit_by": "t1"}, "t3": {"limit_by": "t1"}})
        self.assertEqual(out["runs"]["b"], {"t1": CRASH, "t2": LIMIT, "t3": {"limit_by": "t2"}})
        self.assertEqual((out["limited"], out["handed"], out["killed"]), ({"a": "t1", "b": "t2", "c": "t3"}, {}, {}))
        self.assertEqual(out["state"], {"a": "limit", "b": "limit", "c": "limit"})
        self.assertEqual(later["runs"], {m: {"t4": {"limit_by": t}} for m, t in out["limited"].items()})
        # a failed check before the limit is a kill as always; the limit of a killed mutant is never reached
        out, _ = self.group({"t1": {"a": FAIL}, "t2": {}}, ["a"], ["t1", "t2"])
        self.assertEqual(out["runs"]["a"]["t2"], {"killed_by": "t1"})

    def test_a_test_that_does_not_reach_the_mutant_is_not_a_run_and_not_a_kill(self):
        out, _ = self.group({"t1": {"a": UNREACHED}, "t2": {"a": UNREACHED}}, ["a"], ["t1", "t2"])
        self.assertEqual(out["runs"]["a"], {"t1": UNREACHED, "t2": UNREACHED})
        self.assertEqual((out["killed"], out["state"]), ({}, {"a": "pass"}))

    def test_a_test_whose_reach_run_executed_no_open_mutant_is_not_started(self):
        # a: index 1, b: index 2. t1 reaches only b; t2 reaches only a; t3 reaches both.
        plan = {"t1": {"a": UNREACHED, "b": FAIL}, "t2": {"a": PASS}, "t3": {"a": PASS}}
        out, starts = self.group(plan, ["a", "b"], ["t0", "t1", "t2", "t3"], reach={"t0": set(), "t1": {2}, "t2": {1}, "t3": {1, 2}})
        self.assertEqual(starts, [("t1", ["a", "b"]), ("t2", ["a"]), ("t3", ["a"])])      # t0 never; b is closed after t1
        self.assertEqual(out["runs"]["a"], {"t0": UNREACHED, "t1": UNREACHED, "t2": PASS, "t3": PASS})
        self.assertEqual(out["runs"]["b"], {"t0": UNREACHED, "t1": FAIL, "t2": {"killed_by": "t1"}, "t3": {"killed_by": "t1"}})
        self.assertEqual(sorted(out["baseline"]), ["t1", "t2", "t3"])
        # a test that reaches only a mutant that is already killed is not started either
        out, starts = self.group({"t1": {"a": UNREACHED, "b": FAIL}, "t2": {}}, ["a", "b"], ["t1", "t2"], reach={"t1": {2}, "t2": {2}})
        self.assertEqual((starts, out["runs"]["a"]), ([("t1", ["a", "b"])], {"t1": UNREACHED, "t2": UNREACHED}))

    def test_a_kill_of_the_group_before_skips_every_test_and_the_state_is_carried(self):
        prior = {"killed": {"a": "t0", "zz": "t0"}, "state": {"a": "assert", "b": "crash", "c": "pass"}}
        plan = {"t1": {"b": PASS, "c": PASS}, "t2": {"b": PASS, "c": PASS}}
        out, starts = self.group(plan, ["a", "b", "c"], ["t1", "t2"], prior)
        self.assertEqual(out["runs"]["a"], {"t1": {"killed_by": "t0"}, "t2": {"killed_by": "t0"}})
        self.assertEqual(starts, [("t1", ["b", "c"]), ("t2", ["b", "c"])])
        self.assertEqual((out["killed"], out["state"]), ({"a": "t0"}, {"a": "assert", "b": "crash", "c": "pass"}))
        # all killed before: nothing is started at all
        out, starts = self.group({}, ["a"], ["t1", "t2"], {"killed": {"a": "t0"}, "state": {"a": "assert"}})
        self.assertEqual((starts, out["baseline"]), ([], {}))

    def test_without_the_stop_rule_everything_runs_and_the_state_is_still_kept(self):
        plan = {"t1": {"a": FAIL}, "t2": {"a": FAIL}}
        out, starts = self.group(plan, ["a"], ["t1", "t2"], {"killed": {"a": "t0"}, "state": {"a": "assert"}}, stop="never")
        self.assertEqual(out["runs"]["a"], {"t1": FAIL, "t2": FAIL})
        self.assertEqual((out["killed"], out["state"], len(starts)), ({}, {"a": "assert"}, 2))

    def test_a_mutant_that_is_in_no_schema_gets_no_runs_here(self):
        out, starts = self.group({"t1": {"a": PASS}}, ["a", "outside"], ["t1"], index={"a": 7})
        self.assertEqual((sorted(out["runs"]), out["state"], starts), (["a"], {"a": "pass"}, [("t1", ["a"])]))

    def test_the_stop_is_the_one_v1_makes(self):
        for record, stops in ((PASS, False), (FAIL, True), (CRASH, False), (LIMIT, False),
                              (dict(FAIL, rc=0), False), (dict(FAIL, timed_out=True), False)):
            self.assertEqual(tool.stop_kill(record), stops)
            out, _ = self.group({"t1": {"a": record}, "t2": {"a": PASS}}, ["a"], ["t1", "t2"])
            self.assertEqual("killed_by" in out["runs"]["a"]["t2"], stops)


class StatusTest(unittest.TestCase):
    def read(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "status.txt")
            with open(path, "w", encoding="ascii") as handle:
                handle.write(text)
            return runner.read_status(path)

    def test_lines(self):
        self.assertEqual(self.read("baseline 0 0 12 3\nab12 unreached\ncd34 -1 1 600 510\n"),
                         {"baseline": (0, 0, 12, 3), "ab12": None, "cd34": (-1, 1, 600, 510)})

    def test_a_mutant_named_twice_or_a_broken_line_is_an_error(self):
        for text in ("a 0 0 1 1\na unreached\n", "a 0 0 1\n", "a reached\n"):
            with self.assertRaises(SystemExit):
                self.read(text)

    def test_the_tables_give_each_mutant_one_index(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for n, entries in enumerate(([{"id": "a", "index": 1}], [{"id": "b", "index": 2}], [{"id": "a", "index": 3}])):
                paths.append(os.path.join(tmp, "t%d.json" % n))
                runner.write_json(paths[-1], {"entries": entries})
            self.assertEqual(runner.schema_index(paths[:2]), {"a": 1, "b": 2})
            with self.assertRaises(SystemExit):
                runner.schema_index(paths)


if __name__ == "__main__":
    unittest.main()
