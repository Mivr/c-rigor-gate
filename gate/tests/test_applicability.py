"""#34: where each check applies, decided from computed facts (`applicability`, the gate `applicability`, and the gates
that read its table: `fuzz`, `sim`, the merge tier). A declared profile can only add checks."""

import dataclasses
import json
import os
from types import SimpleNamespace
from unittest import mock

from rigor_lib import applicability, applicability_judge, facts_third_party, fuzz_gate, grade_applicability, grade_pipeline
from rigor_lib import jsonio, profiles, sim_policy, verdict
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult
from tests import test_fuzz_gate_helpers as fh
from tests import test_sim_judge_helpers as sh
from tests.helpers import GATE_DIR, TempDirTestCase, run_rigor
from tests.test_profiles import facts, structure

PARSER_TYPE = "int ( unsigned_char * , unsigned_long )"
LVGL = "gate//third_party/lvgl:lvgl"
PURE_TECHNIQUES = ["model_or_property", "msan", "mutation_zero_survivors", "perf_class", "pseudo_tested_zero",
                   "structure_caps", "tests_release_san"]


def labelled(label, kind="c_library", **kw):
    return dataclasses.replace(facts(kind=kind, **kw), label=label)


def parser_module(label="//m:m"):
    return labelled(label, defined=["parse_run"]), structure(("parse_run", PARSER_TYPE))


def policy(**tables):
    return {"module": {label: table for label, table in tables.items()}}


def third():
    return facts_third_party.ThirdParty(frozenset([LVGL]), ("lv_", "lvgl_"))


def build(document, facts_by_label, structures):
    return applicability.build(document, facts_by_label, structures, third())


def rules(found, severity="error"):
    return sorted(item["rule"] for item in found if item["severity"] == severity)


class Rows(TempDirTestCase):
    def test_a_declared_pure_module_with_a_parser_entry_point_is_a_parser_and_must_be_fuzzed(self):
        lib, st = parser_module()
        table, found = build({"module": {"//m:m": {"profile": "pure"}}}, {"//m:m": lib}, {"//m:m": st})
        entry = table["modules"]["//m:m"]
        self.assertEqual(entry["profiles"], ["parser", "pure"])
        self.assertEqual(entry["declared"], ["pure"])
        self.assertEqual(entry["facts"], [["parser", "F-parser", "parse_run"]])
        self.assertIn("fuzz", entry["techniques"])
        (item,) = [f for f in found if f["severity"] == "error"]
        self.assertEqual((item["rule"], item["module"], item["profile"], item["floor_rule"], item["function"]),
                         ("profile-below-floor", "//m:m", "parser", "F-parser", "parse_run"))

    def test_a_module_linking_the_ui_toolkit_is_ui_without_declaring_it(self):
        ui = labelled("//m:ui", deps=[LVGL], undefined=["lv_obj_create"])
        table, found = build({}, {"//m:ui": ui}, {"//m:ui": structure()})
        entry = table["modules"]["//m:ui"]
        self.assertEqual(entry["profiles"], ["adapter", "ui"])
        for technique in ("whole_app_simulation", "oracle_trace_replay", "catalogue_and_layout"):
            self.assertIn(technique, entry["techniques"])
        self.assertNotIn("fuzz", entry["techniques"])   # an adapter is fuzzed only if it parses
        self.assertEqual(rules(found), [])

    def test_a_pure_module_gets_only_the_pure_techniques(self):
        lib = labelled("//m:p", undefined=["memcpy"], defined=["f"])
        table, found = build({"module": {"//m:p": {"profile": ["pure"]}}}, {"//m:p": lib},
                             {"//m:p": structure(("f", "int ( int , int )"))})
        self.assertEqual(table["modules"]["//m:p"],
                         {"kind": "c_library", "facts": [], "declared": ["pure"], "profiles": ["pure"],
                          "techniques": PURE_TECHNIQUES})
        self.assertEqual(rules(found), [])

    def test_a_declaration_only_adds_never_removes(self):
        lib = labelled("//m:p", defined=["f"])
        for declared, want in ((None, ["pure"]), ("ui", ["pure", "ui"]), (["safety", "wiring"], ["pure", "safety", "wiring"])):
            table, found = build(policy(**{"//m:p": {} if declared is None else {"profile": declared}}), {"//m:p": lib},
                                 {"//m:p": structure()})
            self.assertEqual(table["modules"]["//m:p"]["profiles"], want, declared)
            self.assertTrue(set(applicability.techniques(["pure"])) <= set(table["modules"]["//m:p"]["techniques"]))
            self.assertEqual(rules(found), [])

    def test_every_forced_profile_missing_from_a_declaration_is_a_finding(self):
        lib = labelled("//m:a", undefined=["read", "pthread_create", "lv_label_create"], data=[("g", 4, "bss", True)])
        table, found = build(policy(**{"//m:a": {"profile": ["adapter"]}}), {"//m:a": lib}, {"//m:a": structure()})
        self.assertEqual(table["modules"]["//m:a"]["profiles"], ["adapter", "concurrent", "ui", "wiring"])
        self.assertEqual(sorted((f["profile"], f["floor_rule"]) for f in found if f["severity"] == "error"),
                         [("concurrent", "F-concurrent"), ("ui", "F-ui"), ("wiring", "F-wiring")])

    def test_no_declaration_is_no_contradiction(self):
        lib, st = parser_module()
        _, found = build({}, {"//m:m": lib}, {"//m:m": st})
        self.assertEqual(rules(found), [])

    def test_an_unknown_declared_profile_is_a_finding(self):
        lib = labelled("//m:p", defined=["f"])
        table, found = build(policy(**{"//m:p": {"profile": ["pure", "gui"]}}), {"//m:p": lib}, {"//m:p": structure()})
        self.assertEqual([(f["rule"], f["profile"]) for f in found if f["severity"] == "error"], [("profile-unknown", "gui")])
        self.assertEqual(table["modules"]["//m:p"]["techniques"], PURE_TECHNIQUES)   # the unknown name adds nothing

    def test_compiled_code_without_structure_facts_is_structure_missing(self):
        lib, _ = parser_module()
        table, found = build({}, {"//m:m": lib}, {})
        self.assertEqual(rules(found), ["structure-missing"])
        header_only = dataclasses.replace(facts(), label="//m:h", units=())
        self.assertEqual(rules(build({}, {"//m:h": header_only}, {})[1]), [])

    def test_only_modules_with_product_sources_need_structure_facts(self):
        # A c_catalog or c_embed module compiles a generated unit and has no product source: `structure` builds
        # nothing for it, and that is no defect. A module with sources whose structure facts are missing still is.
        lib, _ = parser_module()
        generated = labelled("//cat:catalog", defined=["cv_catalog"])
        found = applicability.build({}, {"//m:m": lib, "//cat:catalog": generated}, {}, third(), frozenset(["//m:m"]))[1]
        self.assertEqual([(f["rule"], f["module"]) for f in found if f["severity"] == "error"],
                         [("structure-missing", "//m:m")])
        self.assertEqual(rules(applicability.build({}, {"//cat:catalog": generated}, {}, third(), frozenset())[1]), [])

    def test_only_graded_product_modules_get_a_row(self):
        everything = {label: labelled(label, kind=kind) for label, kind in (
            ("//p:lib", "c_library"), ("//p:bin", "c_binary"), ("//p:sim", "c_sim"), ("//p:t", "c_test"),
            ("//p:fz", "c_fuzz"), ("gate//ctest:ctest", "c_library"))}
        table, _ = build({}, everything, {label: structure() for label in everything})
        self.assertEqual(sorted(table["modules"]), ["//p:bin", "//p:lib", "//p:sim"])

    def test_fuzz_follows_the_parser_fact_and_its_qualified_cells(self):
        self.assertIn("fuzz", applicability.techniques(["parser"]))
        for names in (["adapter"], ["safety"], ["pure"], ["ui", "wiring"]):
            self.assertNotIn("fuzz", applicability.techniques(names), names)
        self.assertIn("fuzz", applicability.techniques(["adapter", "parser"]))
        self.assertEqual(applicability.techniques([]), [])

    def test_the_policy_shape_is_checked(self):
        with self.assertRaises(InternalError):
            build({"module": {"//m:p": {"profile": 3}}}, {"//m:p": labelled("//m:p")}, {"//m:p": structure()})


class Table(TempDirTestCase):
    def table(self):
        lib, st = parser_module()
        ui = labelled("//m:ui", deps=[LVGL])
        return build(policy(**{"//m:m": {"profile": "pure"}}), {"//m:m": lib, "//m:ui": ui},
                     {"//m:m": st, "//m:ui": structure()})[0]

    def test_it_round_trips_and_selects(self):
        path = self.tmp / "t.json"
        path.write_bytes(applicability.table_bytes(self.table()))
        loaded = applicability.load_table(str(path))
        self.assertEqual(loaded, self.table())
        self.assertEqual(applicability.with_technique(loaded, "fuzz"), ["//m:m"])
        self.assertEqual(applicability.with_profiles(loaded, ["ui", "safety"]), ["//m:ui"])
        self.assertEqual(applicability.profiles_of(loaded)["//m:ui"], ("adapter", "ui"))

    def test_the_findings_carry_every_row_and_the_sha256_of_the_file(self):
        table = self.table()
        found = applicability.info_findings(table)
        self.assertEqual([f["module"] for f in found if f["rule"] == "applies"], ["//m:m", "//m:ui"])
        (digest,) = [f for f in found if f["rule"] == "applicability-table"]
        self.assertEqual(digest["sha256"], jsonio.sha256_hex(applicability.table_bytes(table)))
        self.assertTrue(all(f["severity"] == "info" for f in found))

    def test_a_malformed_table_is_exit_2(self):
        good = self.table()
        bad_rows = []
        for key, value in (("techniques", ["fuzz"]), ("profiles", ["pure"]), ("kind", "c_test"), ("facts", [["x"]]),
                           ("declared", ["safety"]), ("profiles", ["pure", "parser"])):
            row = dict(good["modules"]["//m:m"], **{key: value})
            bad_rows.append({"//m:m": row})
        missing = dict(good["modules"]["//m:m"])
        del missing["kind"]
        bad_rows += [{"//m:m": missing}, {"gate//m:m": good["modules"]["//m:m"]}]
        documents = [{"schema": "applicability/0", "modules": {}}, {"schema": applicability.SCHEMA}, [],
                     {"schema": applicability.SCHEMA, "modules": []}]
        documents += [{"schema": applicability.SCHEMA, "modules": rows} for rows in bad_rows]
        path = self.tmp / "t.json"
        for document in documents:
            path.write_text(json.dumps(document))
            with self.assertRaises(InternalError, msg=document):
                applicability.load_table(str(path))
        path.write_text("{")
        with self.assertRaises(InternalError):
            applicability.load_table(str(path))


class Step(TempDirTestCase):
    def grading(self, status="PASS", facts_dir=None):
        product = self.sub("product") / "product.toml"
        (self.sub("product") / "policy.toml").write_text('[module."//p:parse"]\nprofile = "pure"\n', encoding="utf-8")
        built = "no facts" if facts_dir is None else SimpleNamespace(directory=str(facts_dir), metadata={})
        g = SimpleNamespace(args=SimpleNamespace(product=str(product)), work=str(self.sub("work")),
                            status={} if status is None else {"structure": status}, facts=built, applicability=None)
        return g

    def run_step(self, g, structures):
        with mock.patch.object(applicability_judge, "load_structures", return_value=structures), \
                mock.patch.object(grade_applicability.facts_third_party, "load", return_value=third()):
            return grade_applicability.applicability_gate(g)

    def facts_dir(self):
        return fh.default_facts(self.tmp / "facts")

    def test_a_module_structure_did_not_build_for_is_no_finding(self):
        g = self.grading("PASS", self.facts_dir())
        g.structure_modules = frozenset()          # `structure` found no module with product sources
        self.assertEqual(rules(self.run_step(g, {}).findings), [])
        g.structure_modules = None                 # unknown: every module with compiled units needs them
        self.assertEqual(rules(self.run_step(g, {}).findings), ["structure-missing"])

    def test_it_is_not_run_unless_structure_ran_and_the_facts_exist(self):
        for g in (self.grading(None, self.facts_dir()), self.grading("PASS", None)):
            self.assertIsNone(self.run_step(g, {}))
            self.assertIsNone(g.applicability)

    def test_it_writes_the_table_and_a_contradicting_declaration_fails_it(self):
        for status in ("PASS", "FAIL"):   # a structure finding does not stop it: the facts are there
            g = self.grading(status, self.facts_dir())
            result = self.run_step(g, {"//p:parse": structure(("parse_run", PARSER_TYPE))})
            self.assertIsInstance(result, GateResult)
            self.assertEqual((result.gate, result.status), ("applicability", "FAIL"))
            self.assertEqual(rules(result.findings), ["profile-below-floor"])
            self.assertEqual(g.applicability, os.path.join(g.work, "applicability.json"))
            table = applicability.load_table(g.applicability)
            self.assertEqual(sorted(table["modules"]), ["//p:parse"])   # the c_fuzz target has no row
            self.assertEqual(table["modules"]["//p:parse"]["profiles"], ["parser", "pure"])

    def test_the_table_is_bound_into_the_verdict_core(self):
        g = self.grading("PASS", self.facts_dir())
        parsing = self.run_step(g, {"//p:parse": structure(("parse_run", PARSER_TYPE))})
        (digest,) = [f for f in parsing.findings if f["rule"] == "applicability-table"]
        self.assertEqual(digest["sha256"], jsonio.sha256_hex(jsonio.read_bytes(g.applicability)))
        flat = self.run_step(self.grading("PASS", self.facts_dir()), {"//p:parse": structure(("parse_run", "int ( int )"))})
        self.assertEqual(flat.status, "PASS")
        entries = [verdict.gate_entry("applicability", json.loads(r.to_json_bytes())) for r in (parsing, flat)]
        self.assertNotEqual(entries[0]["findings_sha256"], entries[1]["findings_sha256"])

    def test_registration(self):
        ids = [gate_id for gate_id, _ in grade_pipeline.GATES]
        self.assertEqual(ids[ids.index("mode-divergence") + 1], "applicability")
        self.assertLess(ids.index("symbols"), ids.index("applicability"))
        for reader in ("fuzz", "sim", "mutants", "mutants-witness"):
            self.assertLess(ids.index("applicability"), ids.index(reader))
        self.assertFalse(getattr(dict(grade_pipeline.GATES)["applicability"], "needs_toolchain", False))
        self.assertEqual(verdict.read_order(str(GATE_DIR / "order.txt")), ids)
        for reader in ("fuzz", "sim", "mutants", "witness-tests"):
            self.assertTrue({"structure", "applicability"} <= grade_pipeline.selection([reader], ids), reader)
        self.assertNotIn("applicability", grade_pipeline.selection(["oracle"], ids))


class Readers(TempDirTestCase):
    """The gates that used to read the declared profile read the table: a declaration cannot take a module out."""

    def table_file(self, rows):
        path = self.tmp / "applicability.json"
        path.write_bytes(jsonio.canonical_dumps({"schema": applicability.SCHEMA, "modules": rows}))
        return path

    def parser_row(self, declared=("pure",)):
        names = sorted({"parser"} | set(declared))
        return {"kind": "c_library", "facts": [["parser", "F-parser", "parse_run"]], "declared": sorted(declared),
                "profiles": names, "techniques": applicability.techniques(names)}

    def test_fuzz_requires_every_module_the_table_gives_fuzz(self):
        pol = self.tmp / "policy.toml"
        pol.write_text('[module."//p:parse"]\nprofile = ["pure"]\n[module."//p:other"]\nfuzz = true\nfuzz_runs = 9\n')
        table = applicability.load_table(str(self.table_file({fh.LIB: self.parser_row()})))
        self.assertEqual(fuzz_gate.load_policy(str(pol), table), {"//p:parse": fuzz_gate.DEFAULT_RUNS, "//p:other": 9})
        self.assertEqual(fuzz_gate.load_policy(str(pol)), {"//p:other": 9})
        pol.write_text('[module."//p:parse"]\nfuzz_runs = 7\n')   # a budget for a module only the facts require
        self.assertEqual(fuzz_gate.load_policy(str(pol), table), {"//p:parse": 7})
        pol.write_text("")
        self.assertEqual(fuzz_gate.load_policy(str(pol), table), {"//p:parse": fuzz_gate.DEFAULT_RUNS})

    def test_rigor_fuzz_with_the_table_reports_fuzz_missing_for_a_declared_pure_module(self):
        facts_dir = fh.default_facts(self.tmp / "facts", with_target=False)
        results = self.sub("results")
        (results / "index.json").write_text("{}")
        pol = self.tmp / "policy.toml"
        pol.write_text('[module."//p:parse"]\nprofile = ["pure"]\n')
        out = self.tmp / "out.json"
        base = ["fuzz", "--results", results, "--policy", pol, "--facts", facts_dir, "--out", out]
        self.assertExit(run_rigor(base), 0)
        outcome = run_rigor(base + ["--applicability", self.table_file({fh.LIB: self.parser_row()})])
        self.assertExit(outcome, 1)
        self.assertEqual([f["rule"] for f in json.loads(out.read_text())["findings"]], ["fuzz-missing"])
        (self.tmp / "bad.json").write_text("{}")
        self.assertExit(run_rigor(base + ["--applicability", self.tmp / "bad.json"]), 2)

    def ui_row(self):
        return {"kind": "c_library", "facts": [["adapter", "F-adapter", LVGL], ["ui", "F-ui", LVGL]], "declared": [],
                "profiles": ["adapter", "ui"], "techniques": applicability.techniques(["adapter", "ui"])}

    def test_sim_requires_every_module_whose_computed_profiles_meet_sim_profiles(self):
        pol = self.tmp / "policy.toml"
        pol.write_text('[sim]\nprofiles = ["ui"]\n[module."//p:ui"]\nallow = []\n[module."//p:decl"]\nprofile = "ui"\n')
        policy = sim_policy.load_policy(str(pol))
        table = applicability.load_table(str(self.table_file({"//p:ui": self.ui_row()})))
        self.assertEqual(sim_policy.profile_modules(str(pol), policy, table), ["//p:decl", "//p:ui"])
        self.assertEqual(sim_policy.profile_modules(str(pol), policy), ["//p:decl"])

    def test_rigor_sim_with_the_table_reports_the_unreached_ui_module(self):
        facts_dir = sh.facts(self.tmp / "facts", extra=[("//p:ui", "c_library")])
        results = self.tmp / "results"
        sh.write_run(results)
        pol = self.tmp / "policy.toml"
        pol.write_text('[sim]\nprofiles = ["ui"]\n[sim.seeds]\nmerge = 1\nnightly = 1\n[sim.soak_days]\nmerge = 0\nnightly = 0\n')
        salt = self.tmp / "salt"
        salt.write_text(sh.SALT.hex() + "\n")
        out = self.tmp / "out.json"
        base = ["sim", "--results", results, "--policy", pol, "--facts", facts_dir, "--salt", salt, "--out", out]
        self.assertExit(run_rigor(base), 0)
        self.assertExit(run_rigor(base + ["--applicability", self.table_file({"//p:ui": self.ui_row()})]), 1)
        self.assertEqual([(f["rule"], f["module"]) for f in json.loads(out.read_text())["findings"]],
                         [("sim-module-unreached", "//p:ui")])

    def test_the_ui_toolkit_of_the_rule_is_the_one_the_gate_ships(self):
        self.assertIn(LVGL, profiles.UI_TOOLKIT_LABELS)
        self.assertIn(LVGL, facts_third_party.load().allowed)
