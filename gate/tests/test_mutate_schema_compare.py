"""Report and comparison of the schema engine (mutate/schema/schema_compare.py, T124, T142, T143): the class of a
mutant, the merge of the build's files into one report (the T143 manifest: every listed mutant in the schema, the
standalone compiles of the unsettled ones), and the v1-against-schema comparison with the rule behind each
disagreement."""

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("mutate_schema_compare", HERE.parent.parent / "mutate" / "schema" / "schema_compare.py")
cmp = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cmp)

PASS = '{"asserts":1,"id":"t/a","reason":"","status":"pass"}\n{"summary":{"passed":1,"total":1}}\n'
FAIL = '{"asserts":1,"id":"t/a","reason":"0 of 0 checks failed; first: (not stored)","status":"fail"}\n{"summary":{"passed":0,"total":1}}\n'
CRASHED = '{"asserts":1,"id":"t/a","reason":"killed by signal #","status":"fail"}\n{"summary":{"passed":0,"total":1}}\n'


def run(rc=0, results=PASS, timed_out=False):
    return {"rc": rc, "timed_out": timed_out, "results": results}


LIMIT = run(-9, None, True)  # a run stopped at a limit


class ClassTest(unittest.TestCase):
    def test_outcomes(self):
        self.assertEqual(cmp.outcome(run()), "pass")
        self.assertEqual(cmp.outcome(run(1, FAIL)), "assert")
        self.assertEqual(cmp.outcome(run(1, CRASHED)), "crash")
        self.assertEqual(cmp.outcome(run(-1, None)), "crash")
        self.assertEqual(cmp.outcome(run(0, PASS, True)), "crash")
        self.assertEqual(cmp.outcome(run(0, FAIL)), "bad")      # the status disagrees with the results
        self.assertEqual(cmp.outcome(run(1, PASS)), "bad")
        self.assertEqual(cmp.outcome(run(0, "!\n")), "bad")      # a line that does not parse
        self.assertEqual(cmp.outcome(run(0, '{"id":"t/a","status":"skip","asserts":0,"reason":""}\n')), "bad")

    def test_classes(self):
        self.assertEqual(cmp.classify({"a": run(), "b": run(1, FAIL)}), "killed-assert")
        self.assertEqual(cmp.classify({"a": run(1, CRASHED), "b": run()}), "killed-crash")
        self.assertEqual(cmp.classify({"a": run(1, CRASHED), "b": run(1, FAIL)}), "killed-assert")
        self.assertEqual(cmp.classify({"a": run(), "b": {"unreached": True}}), "survived")
        self.assertEqual(cmp.classify({"a": {"unreached": True}}), "unreached")
        self.assertEqual(cmp.classify({"a": run(), "b": {"killed_by": "a"}}), "killed-assert")  # v1's skipped run
        self.assertEqual(cmp.classify({"a": run(0, FAIL)}), "bad-results")

    def test_a_limit_is_killed_limit_only_when_a_limit_stop_is_final(self):
        # T143: with `confirm = "limit-final"` (limits=True) a run stopped at a limit is final and its own class
        self.assertEqual(cmp.classify({"a": LIMIT, "b": {"limit_by": "a"}}, limits=True), "killed-limit")
        self.assertEqual(cmp.classify({"a": run(), "b": LIMIT}, limits=True), "killed-limit")
        self.assertEqual(cmp.classify({"a": LIMIT, "b": run()}), "killed-crash")          # otherwise a crash, as v1
        self.assertEqual(cmp.classify({"a": run(1, FAIL), "b": LIMIT}, limits=True), "killed-assert")
        self.assertEqual(cmp.classify({"a": run(1, CRASHED), "b": LIMIT}, limits=True), "killed-limit")
        self.assertEqual(cmp.classify({"a": run(1, CRASHED)}, limits=True), "killed-crash")  # a crash is not a limit
        self.assertTrue(cmp.same_class("killed-limit", "killed-crash") and cmp.same_class("killed-crash", "killed-limit"))
        self.assertFalse(cmp.same_class("killed-limit", "killed-assert") or cmp.same_class("killed-limit", "survived"))
        self.assertFalse(cmp.made({"limit_by": "a"}) or cmp.made({"left_to_v1": "a"}) or cmp.made({"killed_by": "a"}))

    def test_the_runs_saved_by_stopping_at_the_first_kill(self):
        runs = {"a": run(), "b": run(1, FAIL), "c": run(), "d": {"unreached": True}, "e": run(1, FAIL)}
        self.assertEqual(cmp.saved_runs(["a", "b", "c", "d", "e"], runs), 2)
        self.assertEqual(cmp.saved_runs(["a", "c"], {"a": run(), "c": run()}), 0)
        stopped = {"a": run(), "b": run(1, FAIL), "c": {"killed_by": "b"}, "d": {"killed_by": "b"}}
        self.assertEqual(cmp.saved_runs(["a", "b", "c", "d"], stopped), 0)   # T142: with the stop rule none is made
        self.assertEqual(cmp.classify(stopped), "killed-assert")


def v1_mutant(mid, runs, o0=None, hash_="h", file="m.c", status="ok"):
    comp = {"status": status, "hash": hash_ if status == "ok" else ""}
    if o0:
        comp["o0"] = {"status": "ok", "hash": o0}
    return {"id": mid, "file": file, "line": 3, "operator": "relational", "function": "f", "original": "<",
            "replacement": "<=", "compile": comp, "runs": runs}


def schema_mutant(mid, klass, runs=None, status="eligible", v1=None, schema_class=None):
    """A mutant of a schema report. V1: its standalone compile's decision (None: it had none)."""
    m = {"id": mid, "file": "m.c", "line": 3, "operator": "relational", "function": "f", "original": "<",
         "replacement": "<=", "status": status, "runs": runs or {}}
    if klass is not None:
        m["class"] = klass
    if schema_class is not None:
        m["schema_class"] = schema_class
    if v1 is not None:
        m["standalone"] = {"status": "unviable" if v1 == "unviable" else "ok", "hash": "h", "v1": v1}
    return m


V1 = {"sources": [{"file": "m.c", "baseline": {"hash": "base"}, "baseline_o0": {"hash": "base0"}}]}


class CompareTest(unittest.TestCase):
    def compare(self, v1_mutants, schema_mutants):
        return cmp.compare(dict(V1, mutants=v1_mutants), {"mutants": schema_mutants})

    def test_agreement_and_unreached_equals_survived(self):
        result = self.compare(
            [v1_mutant("a", {"t": run(1, FAIL)}), v1_mutant("b", {"t": run()}, hash_="g"), v1_mutant("c", {"t": run(1, CRASHED)}, hash_="k")],
            [schema_mutant("a", "killed-assert"), schema_mutant("b", "unreached"), schema_mutant("c", "killed-crash")])
        self.assertEqual((result["compared"], result["agree"], result["unexplained"]), (3, 3, 0))

    def test_a_disagreement_is_listed_with_place_operator_and_both_records(self):
        result = self.compare([v1_mutant("a", {"t": run(1, FAIL)})], [schema_mutant("a", "survived", {"t": run()})])
        [d] = result["disagreements"]
        self.assertEqual((d["file"], d["line"], d["operator"], d["v1"], d["schema"]), ("m.c", 3, "relational", "killed-assert", "survived"))
        self.assertEqual(d["v1_runs"], {"t": run(1, FAIL)})
        self.assertEqual(d["schema_runs"], {"t": run()})
        self.assertEqual((result["unexplained"], d["rule"], result["by_rule"]), (1, "neither", {"neither": 1}))

    def test_a_kill_of_a_mutant_no_test_reaches_is_a_disagreement(self):
        result = self.compare([v1_mutant("a", {"t": run(1, FAIL)})], [schema_mutant("a", "unreached", {"t": {"unreached": True}})])
        self.assertEqual(result["unexplained"], 1)

    def test_a_mutant_v1_ran_at_o0_after_the_optimiser_folded_it_is_explained(self):
        folded = v1_mutant("a", {"t": run(1, FAIL)}, o0="low", hash_="base")   # -O2 object equals the baseline's
        result = self.compare([folded], [schema_mutant("a", "survived", {"t": run()})])
        self.assertEqual((len(result["disagreements"]), result["unexplained"]), (1, 0))
        self.assertTrue(result["disagreements"][0]["explained"])
        self.assertEqual(result["disagreements"][0]["rule"], "neither")

    def test_the_first_of_two_mutants_with_one_object_is_not_a_folded_run(self):
        first = v1_mutant("a", {"t": run(1, FAIL)}, o0="x", hash_="same")
        second = v1_mutant("b", {"t": run(1, FAIL)}, o0="y", hash_="same")
        self.assertEqual(cmp.folded_live(dict(V1, mutants=[first, second])), {("m.c", "b")})

    def test_only_mutants_with_a_class_or_a_v1_verdict_are_compared_and_a_missing_v1_mutant_is_unexplained(self):
        # A mutant outside the schema without a standalone compile (confirm = "none") has no class: not compared.
        unclassed = schema_mutant("a", None, status="ineligible")
        result = self.compare([v1_mutant("a", {"t": run()})], [unclassed, schema_mutant("zz", "survived")])
        self.assertEqual((result["compared"], result["unexplained"]), (1, 1))
        self.assertEqual(result["disagreements"][0]["why"], "v1 has no such mutant")
        confirmed = dict(schema_mutant("a", "survived", status="ineligible", v1="live"), confirm={"t": run()})
        result = self.compare([v1_mutant("a", {"t": run()})], [confirmed])
        self.assertEqual((result["compared"], result["agree"], result["raw"]["compared"]), (1, 1, 0))

    def test_v1_verdicts_follow_derive(self):
        report = dict(V1, mutants=[
            v1_mutant("u", {}, status="unviable"),
            v1_mutant("e", {}, hash_="base", o0="base0"),       # the baseline's object at -O2 and at -O0
            v1_mutant("l", {"t": run()}, hash_="base", o0="low"),  # folded at -O2 only: live, run at -O0
            v1_mutant("p", {"t": run()}, hash_="p", o0="p0"),
            v1_mutant("d", {}, hash_="p", o0="p0"),            # p's objects: a duplicate
            v1_mutant("n", {}, hash_="p")])                    # folded, no -O0 result: unrun
        self.assertEqual({mid: v for (_, mid), v in cmp.v1_decisions(report).items()},
                         {"u": "unviable", "e": "equivalent", "l": "live", "p": "live", "d": "duplicate", "n": "unrun"})

    def test_a_killed_limit_where_v1_says_crash_agrees_and_where_v1_says_assert_is_the_limit_rule(self):
        result = self.compare([v1_mutant("a", {"t": run(1, CRASHED)}), v1_mutant("b", {"t": run(1, FAIL)}, hash_="g"),
                               v1_mutant("c", {"t": run()}, hash_="k")],
                              [schema_mutant("a", "killed-limit", {"t": LIMIT}, schema_class="killed-limit"),
                               schema_mutant("b", "killed-limit", {"t": LIMIT}, schema_class="killed-limit"),
                               schema_mutant("c", "killed-limit", {"t": LIMIT}, schema_class="killed-limit")])
        self.assertEqual((result["compared"], result["agree"], result["unexplained"]), (3, 1, 0))
        self.assertEqual({d["id"]: (d["v1"], d["rule"], d["explained"]) for d in result["disagreements"]},
                         {"b": ("killed-assert", "limit-final", True), "c": ("survived", "limit-final", True)})
        self.assertEqual(result["by_rule"], {"limit-final": 2})

    def test_a_class_for_a_mutant_v1_does_not_run_is_the_standalone_rule(self):
        v1 = [v1_mutant("p", {"t": run(1, FAIL)}, hash_="p", o0="p0"), v1_mutant("d", {}, hash_="p", o0="p0"),
              v1_mutant("u", {}, status="unviable"), v1_mutant("e", {}, hash_="base", o0="base0"),
              v1_mutant("x", {}, hash_="p", o0="p0")]
        mine = [schema_mutant("p", "killed-assert", {"t": run(1, FAIL)}, schema_class="killed-assert"),
                schema_mutant("d", "killed-assert", {"t": run(1, FAIL)}, schema_class="killed-assert"),   # never compiled
                schema_mutant("u", "killed-limit", {"t": LIMIT}, schema_class="killed-limit"),
                schema_mutant("e", None, {"t": run()}, schema_class="survived", v1="equivalent"),  # the same verdict
                schema_mutant("x", "killed-assert", {"t": run()}, v1="live")]   # live among the unsettled only
        result = self.compare(v1, mine)
        self.assertEqual((result["compared"], result["agree"], result["unexplained"]), (5, 2, 0))
        self.assertEqual({d["id"]: (d["v1"], d["schema"], d["rule"], d["standalone"]) for d in result["disagreements"]},
                         {"d": ("duplicate", "killed-assert", "no-standalone-compile", False),
                          "u": ("unviable", "killed-limit", "no-standalone-compile", False),
                          "x": ("duplicate", "killed-assert", "no-standalone-compile", True)})
        self.assertEqual(result["by_rule"], {"no-standalone-compile": 3})
        self.assertTrue(all("2026-11-28" in d["why"] for d in result["disagreements"]))


class CollectTest(unittest.TestCase):
    """T142's kill actions by batch and test group and its v1-path runs, in T143's manifest: every listed mutant in
    the schema, the standalone compiles of the mutants the schema did not settle (`standalone`)."""

    STANDALONE = {"b": "live", "c": "live", "d": "live", "e": "duplicate"}

    def build(self, tmp, kill_groups, confirm=None, batch=("a", "b", "c", "d", "e"), standalone=None,
              confirm_mode="crashes", standalone_mode="unsettled", unviable=None):
        def put(name, obj):
            path = tmp / name
            path.write_text(json.dumps(obj), encoding="utf-8")
            return str(path)

        mutants = [{"id": i, "file": "m.c", "function": "f", "line": n, "operator": "relational", "original": "<",
                    "replacement": "<="} for n, i in enumerate("abcde", 1)]
        gen = put("gen.json", {"file": "m.c", "sha256": "x", "mutants": mutants})
        table = put("table.json", {"live": 5, "eligible": 3, "compiles": 2, "reasons": {"type-change": 1},
                                   "search": "diagnostics", "rounds": [1],
                                   "entries": [{"index": 1, "id": "a"}, {"index": 2, "id": "b"}, {"index": 3, "id": "e"}],
                                   "ineligible": {"c": "type-change"}, "unviable": ["d"]})
        decided = self.STANDALONE if standalone is None else standalone
        compiles = {}
        for mid, verdict in decided.items():
            info = {"status": "unviable", "hash": "", "detail": "m.c:3:5: error: no"} if mid in (unviable or ()) else \
                {"status": "ok", "hash": "h" + mid}
            compiles[mid] = {"info": put("sa_%s.json" % mid, info), "v1": verdict}
            if verdict in ("equivalent", "duplicate"):
                compiles[mid]["o0"] = put("sa0_%s.json" % mid, {"status": "ok", "hash": "l" + mid})
        manifest = put("manifest.json", {
            "label": "//m:m", "tests": ["t", "u"], "test_groups": [["t"], ["u"]], "batch": 16,
            "confirm_mode": confirm_mode, "standalone_mode": standalone_mode, "stop_on": "assert",
            "baseline_runs": {"t": put("base_t.json", run()), "u": put("base_u.json", run())},
            "sources": [{"rel": "m.c", "gen": gen, "table": table, "listed": list("abcde")}],
            "reach": {"t": put("reach_t.json", {"record": run(), "reached": [1, 3]}),
                      "u": put("reach_u.json", {"record": run(), "reached": [1, 3]})},
            "kills": [{"mutants": list(batch), "groups": [put("kill%d.json" % n, g) for n, g in enumerate(kill_groups)]}],
            "standalone": compiles,
            "confirm": {mid: [put("confirm_%s_%d.json" % (mid, n), {"runs": runs}) for n, runs in enumerate(files)]
                        for mid, files in (confirm or {}).items()}})
        out = str(tmp / "report.json")
        cmp.cmd_collect(["--manifest", manifest, "--out", out])
        return json.loads((tmp / "report.json").read_text(encoding="utf-8"))

    GROUPS = [{"runs": {"a": {"t": run(1, FAIL)}, "b": {"t": {"unreached": True}}, "e": {"t": run()}}, "killed": {"a": "t"},
               "state": {"a": "assert", "b": "pass", "e": "pass"}, "baseline": {"t": run()}},
              {"runs": {"a": {"u": {"killed_by": "t"}}, "b": {"u": {"unreached": True}}, "e": {"u": run()}},
               "killed": {"a": "t"}, "state": {"a": "assert", "b": "pass", "e": "pass"}, "baseline": {"u": run(1, FAIL)}}]
    CONFIRM = {"b": [{"t": run()}, {"u": run()}], "c": [{"t": run(1, FAIL)}, {"u": {"killed_by": "t"}}],
               "d": [{"t": run(1, CRASHED)}, {"u": run()}]}

    def collect(self, *args, **kwargs):
        with tempfile.TemporaryDirectory() as tmp:
            return self.build(Path(tmp), *args, **kwargs)

    def refused(self, *args, **kwargs):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit):
                self.build(Path(tmp), *args, **kwargs)

    def test_the_build_files_are_merged_into_one_report(self):
        report = self.collect(self.GROUPS, self.CONFIRM)
        by_id = {m["id"]: m for m in report["mutants"]}
        self.assertEqual((by_id["a"]["schema_class"], by_id["a"]["class"]), ("killed-assert", "killed-assert"))
        self.assertEqual(by_id["a"]["runs"], {"t": run(1, FAIL), "u": {"killed_by": "t"}})
        self.assertNotIn("confirm", by_id["a"])
        self.assertNotIn("standalone", by_id["a"])          # settled by the schema: never compiled standalone
        self.assertEqual((by_id["b"]["schema_class"], by_id["b"]["class"]), ("unreached", "survived"))  # the v1 path's
        self.assertEqual((by_id["c"]["status"], by_id["c"]["reason"], by_id["c"]["class"]),
                         ("ineligible", "type-change", "killed-assert"))
        self.assertEqual((by_id["d"]["status"], by_id["d"]["class"]), ("schema-unviable", "killed-crash"))
        # T142's `v1-not-run` (a mutant v1 does not run was in no schema): now it is in the schema, and its standalone
        # compile says why v1 does not run it; it has no class.
        self.assertEqual((by_id["e"]["status"], by_id["e"]["schema_class"]), ("eligible", "survived"))
        self.assertEqual(by_id["e"]["standalone"], {"status": "ok", "hash": "he", "v1": "duplicate",
                                                    "o0": {"status": "ok", "hash": "le"}})
        self.assertNotIn("class", by_id["e"])
        summary = report["summary"]
        self.assertEqual(summary["status"], {"eligible": 3, "ineligible": 1, "schema-unviable": 1})
        self.assertEqual(summary["v1_not_run"], {"duplicate": 1})
        self.assertEqual(summary["not_eligible"], {"schema-unviable": 1, "type-change": 1})
        self.assertEqual(summary["schema_classes"], {"killed-assert": 1, "survived": 1, "unreached": 1})
        self.assertEqual(summary["classes"], {"killed-assert": 2, "killed-crash": 1, "survived": 1})
        self.assertEqual(summary["confirmed"], {"not-in-schema": 2, "unreached": 1})
        self.assertEqual((summary["kill_runs"], summary["unreached_pairs"], summary["skipped_after_kill"],
                          summary["confirm_runs"], summary["v1_runs_without_stop"]), (3, 2, 1, 5, 6))
        self.assertEqual((summary["batches"], summary["kill_actions"], summary["unclassified"]), (1, 2, 0))
        self.assertEqual((summary["standalone_mode"], summary["standalone_compiled"], summary["killed_without_standalone"],
                          summary["classed_without_standalone"], summary["equivalent_killed"]), ("unsettled", 4, 1, 1, []))
        self.assertEqual(summary["transitions"], {
            "ineligible -> killed-assert": 1, "killed-assert -> killed-assert": 1, "schema-unviable -> killed-crash": 1,
            "survived -> v1-not-run:duplicate": 1, "unreached -> survived": 1})
        self.assertEqual(report["sources"][0]["table"]["search"], "diagnostics")
        self.assertEqual(summary["baseline_reproduced"], {"t": True, "u": True})
        # the second group's own unmutated run failed a check: it is named, never hidden
        self.assertEqual((summary["action_baselines"], summary["action_baselines_differ"]), (2, [[0, "u"]]))
        # the kill actions said `a` and `e` run in t; so does the reach run of t (1, 3). b (index 2) is in no reach set.
        self.assertEqual(summary["reach_mismatches"], [])

    def test_a_kill_action_whose_baseline_reached_other_sites_than_the_reach_run_is_named(self):
        groups = json.loads(json.dumps(self.GROUPS))
        groups[0]["runs"]["b"]["t"] = run()      # this action's baseline executed the site of b; the reach run did not
        report = self.collect(groups, self.CONFIRM)
        self.assertEqual(report["summary"]["reach_mismatches"], [["b", "t"]])

    def test_no_mutant_is_dropped_silently(self):
        self.refused(self.GROUPS, self.CONFIRM, batch=("a", "b", "c", "e"))   # d is listed and is in no kill batch
        missing = json.loads(json.dumps(self.GROUPS))
        del missing[1]["runs"]["a"]               # a is in the schema and has no entry for test u
        self.refused(missing, self.CONFIRM)
        self.refused(self.GROUPS, dict(self.CONFIRM, c=[{"t": run(1, FAIL)}]))   # the v1 path lost a test of c
        # without the v1 path every mutant the confirm mode sends there is an error, not a quiet survivor ...
        self.refused(self.GROUPS)
        self.refused(self.GROUPS, {k: v for k, v in self.CONFIRM.items() if k != "b"})   # b unreached, not confirmed
        # ... a mutant outside the schema needs its standalone compile, and only a mutant v1 runs a v1 path
        self.refused(self.GROUPS, self.CONFIRM, standalone={"b": "live", "c": "live", "e": "duplicate"})
        self.refused(self.GROUPS, self.CONFIRM, standalone=dict(self.STANDALONE, b="duplicate"))
        # with confirm = "none" (no v1 path) the mutants outside the schema have no class and are counted
        report = self.collect(self.GROUPS, confirm_mode="none", standalone={})
        self.assertEqual(report["summary"]["unclassified"], 2)
        self.assertEqual({m["id"]: m.get("class") for m in report["mutants"]},
                         {"a": "killed-assert", "b": "unreached", "c": None, "d": None, "e": "survived"})

    def test_a_run_left_out_after_a_limit_is_accepted_only_after_that_limit(self):
        # T143, confirm = "limit-final": a stopped at a limit in t; its run in u is not made ({"limit_by": "t"})
        groups = json.loads(json.dumps(self.GROUPS))
        groups[0]["runs"]["a"] = {"t": LIMIT}
        groups[1]["runs"]["a"] = {"u": {"limit_by": "t"}}
        for g in groups:
            g["killed"], g["limited"], g["state"]["a"] = {}, {"a": "t"}, "limit"
        report = self.collect(groups, self.CONFIRM, confirm_mode="limit-final")
        a = {m["id"]: m for m in report["mutants"]}["a"]
        self.assertEqual((a["schema_class"], a["class"], "confirm" in a, "standalone" in a), ("killed-limit", "killed-limit", False, False))
        summary = report["summary"]
        self.assertEqual((summary["killed_limit"], summary["skipped_after_limit"], summary["classes"]["killed-limit"],
                          summary["killed_without_standalone"]), (["a"], 1, 1, 1))
        for bad in ({"u": {"limit_by": "u"}}, {"u": {"limit_by": "x"}}):      # names no run of a stopped at a limit
            broken = json.loads(json.dumps(groups))
            broken[1]["runs"]["a"] = bad
            self.refused(broken, self.CONFIRM, confirm_mode="limit-final")
        passed = json.loads(json.dumps(groups))
        passed[0]["runs"]["a"] = {"t": run()}                                   # t's run of a was not stopped
        self.refused(passed, self.CONFIRM, confirm_mode="limit-final")
        # a limit stop is final: such a mutant must not have v1-path runs
        self.refused(groups, dict(self.CONFIRM, a=[{"t": run(1, FAIL)}, {"u": {"killed_by": "t"}}]),
                     confirm_mode="limit-final", standalone=dict(self.STANDALONE, a="live"))
        # with "crashes" a limit is a crash, and the mutant must go through the v1 path
        self.refused(groups, self.CONFIRM, confirm_mode="crashes")

    def test_an_unviable_standalone_compile_keeps_the_compilers_message_and_no_class(self):
        report = self.collect(self.GROUPS, {k: v for k, v in self.CONFIRM.items() if k != "d"},
                              standalone=dict(self.STANDALONE, d="unviable"), unviable=("d",))
        d = {m["id"]: m for m in report["mutants"]}["d"]
        self.assertEqual((d["standalone"]["status"], d["standalone"]["detail"], d["standalone"]["v1"], "class" in d),
                         ("unviable", "m.c:3:5: error: no", "unviable", False))
        self.assertEqual(report["summary"]["v1_not_run"], {"duplicate": 1, "unviable": 1})

    def test_with_standalone_all_every_mutant_is_compiled_and_an_equivalent_kill_is_listed(self):
        groups = json.loads(json.dumps(self.GROUPS))
        groups[0]["runs"]["e"], groups[1]["runs"]["e"] = {"t": run(1, FAIL)}, {"u": {"killed_by": "t"}}
        for g in groups:
            g["killed"]["e"], g["state"]["e"] = "t", "assert"
        every = dict(self.STANDALONE, a="live", e="equivalent")
        report = self.collect(groups, self.CONFIRM, standalone_mode="all", standalone=every)
        e = {m["id"]: m for m in report["mutants"]}["e"]
        self.assertEqual((e["schema_class"], "class" in e, e["standalone"]["v1"]), ("killed-assert", False, "equivalent"))
        summary = report["summary"]
        self.assertEqual((summary["equivalent_killed"], summary["standalone_compiled"], summary["killed_without_standalone"]),
                         (["e"], 5, 0))
        self.refused(groups, self.CONFIRM, standalone_mode="all", standalone=dict(self.STANDALONE, e="equivalent"))

    def test_a_reach_run_that_differs_from_the_baseline_is_reported_as_not_reproduced(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "b.json").write_text(json.dumps(run()), encoding="utf-8")
            (tmp / "r.json").write_text(json.dumps({"record": run(1, FAIL), "reached": []}), encoding="utf-8")
            same = cmp.baseline_check({"reach": {"t": str(tmp / "r.json")}, "baseline_runs": {"t": str(tmp / "b.json")}})
        self.assertEqual(same, {"t": False})

    def test_the_timing_files_are_summed(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            one = {"t": {"binary_wall_ms": 700, "runs": {"baseline": {"wall_ms": 10, "cpu_ms": 4, "timed_out": 0},
                                                         "a": {"wall_ms": 600, "cpu_ms": 510, "timed_out": 1},
                                                         "b": {"wall_ms": 30, "cpu_ms": 3, "timed_out": 0}}}}
            (tmp / "one.json").write_text(json.dumps(one), encoding="utf-8")
            (tmp / "in.json").write_text(json.dumps([str(tmp / "one.json")]), encoding="utf-8")
            cmp.cmd_timing(["--manifest", str(tmp / "in.json"), "--out", str(tmp / "out.json")])
            total = json.loads((tmp / "out.json").read_text(encoding="utf-8"))
        self.assertEqual((total["actions"], total["binary_starts"], total["baseline_runs"], total["mutant_runs"]), (1, 1, 1, 2))
        self.assertEqual((total["mutant_wall_ms"], total["mutant_cpu_ms"], total["timeouts_cpu"], total["timeouts_wall"],
                          total["timeout_wall_ms"]), (630, 513, 1, 0, 600))


if __name__ == "__main__":
    unittest.main()
