"""Check 59: the lifetime-ending exports of a vendored library, and pointers to its heap objects, belong to the
modules the policy marks `owns_ui_objects`."""

import json

from rigor_lib import cscan
from tests import test_facts
from tests.helpers import TempDirTestCase, run_rigor
from tests.test_cscan import mark
from tests.test_facts import CTEST, GLOBAL, facts, unit

LVGL = "gate//third_party/lvgl:lvgl"
LIFETIME = ("lv_obj_delete", "lv_obj_clean")


def scan(text):
    collector = cscan.Collector((), (), product_cell="root", product_root=".")
    collector.scan(mark("a.c") + text)
    return {(e["name"], e["line"]) for e in collector.result().get("stored", [])}


class ScanStored(TempDirTestCase):
    def test_a_member_a_file_scope_object_and_a_typedef_are_facts(self):
        found = scan("struct ui {\n lv_obj_t *label;\n};\nstatic lv_obj_t *g_screen;\ntypedef lv_obj_t *handle_t;\n")
        self.assertIn(("member lv_obj_t", 2), found)
        self.assertIn(("object lv_obj_t", 4), found)
        self.assertIn(("typedef lv_obj_t", 5), found)

    def test_a_member_of_a_struct_declared_in_a_function_and_a_named_struct_variable_are_facts(self):
        found = scan("int f(void) {\n struct { lv_obj_t *a; } local;\n return 0;\n}\nstruct s { int x; lv_obj_t *b[4]; } v;\n")
        self.assertIn(("member lv_obj_t", 2), found)
        self.assertIn(("member lv_obj_t", 5), found)

    def test_parameters_locals_returns_prototypes_and_callbacks_are_not_storage(self):
        text = ("lv_obj_t *make(lv_obj_t *parent);\nvoid use(lv_obj_t *o) {\n lv_obj_t *p = o;\n (void)p;\n}\n"
                "struct ops { void (*cb)(lv_obj_t *o); lv_obj_t *(*create)(void); };\n")
        self.assertEqual({n for n, _ in scan(text) if n.endswith("lv_obj_t")}, set())

    def test_an_initialiser_is_not_read_as_a_declaration_of_its_values(self):
        found = scan("static lv_obj_t *table[2] = { 0, 0 };\nstatic int n = sizeof(lv_obj_t);\n")
        self.assertEqual([n for n, _ in found if n.endswith("lv_obj_t")], ["object lv_obj_t"])

    def test_a_definition_after_a_function_body_is_still_read(self):
        found = scan("void f(void) { if (1) { } }\nlv_obj_t *after;\n")
        self.assertIn(("object lv_obj_t", 2), found)


def lvgl_dir(case, with_lists=True):
    directory = case.sub("tp")
    (directory / "ALLOWED_LABELS").write_text(LVGL + "\n", encoding="utf-8")
    (directory / "ALLOWED_TEST_LABELS").write_text("", encoding="utf-8")
    (directory / "RESERVED_PREFIXES").write_text("lv_\n", encoding="utf-8")
    if with_lists:
        (directory / "lvgl").mkdir(exist_ok=True)
        (directory / "lvgl" / "LIFETIME_EXPORTS").write_text("lv_obj_clean\nlv_obj_delete\n", encoding="utf-8")
        (directory / "lvgl" / "LIFETIME_TYPES").write_text("lv_obj_t\n", encoding="utf-8")
    return directory


class SymbolsLifetime(TempDirTestCase):
    run_gate = test_facts.FactsCase.run_gate

    def module(self, label="//p:widget", undefined=(), stored=(), kind="c_library"):
        document = facts(label, [unit(defined=["f"], undefined=undefined)], deps=[LVGL], kind=kind)
        document["units"][0]["stored"] = [{"name": n, "file": "p/a.c", "line": i + 3} for i, n in enumerate(stored)]
        return document

    def rules(self, module, extra="", lists=True, label="//p:widget", others=()):
        library = facts(LVGL, [unit("lv.c.o", defined=list(LIFETIME) + ["lv_label_create"], undefined=["memcpy"])],
                        kind="c_third_party")
        policy = GLOBAL + '[module."%s"]\nthird_party = ["%s"]\nallow = ["memcpy"]\n%s' % (label, LVGL, extra)
        outcome, result = self.run_gate("symbols", [module, CTEST, library] + list(others), policy=policy,
                                        expect_code=None,
                                        extra=["--third-party", lvgl_dir(self, lists)])
        return outcome.returncode if hasattr(outcome, "returncode") else None, \
            sorted((f["rule"], f.get("symbol")) for f in (result or {"findings": []})["findings"]
                   if f["rule"] != "unused-allow")

    def test_a_widget_module_that_deletes_objects_fails(self):
        _, got = self.rules(self.module(undefined=["lv_obj_delete", "lv_label_create"]))
        self.assertEqual(got, [("third-party-lifetime-call", "lv_obj_delete")])

    def test_a_pointer_in_a_member_a_global_or_a_typedef_fails(self):
        _, got = self.rules(self.module(stored=["member lv_obj_t", "object lv_obj_t", "typedef lv_obj_t", "member int"]))
        self.assertEqual(got, [("third-party-pointer-stored", "lv_obj_t")] * 3)

    def test_the_owner_module_passes_the_same_facts(self):
        module = self.module(undefined=["lv_obj_delete", "lv_obj_clean"], stored=["object lv_obj_t"])
        self.assertEqual(self.rules(module, extra="owns_ui_objects = true\n")[1], [])

    def test_ownership_is_per_module(self):
        owner = self.module(label="//p:owner", undefined=["lv_obj_clean"])
        policy_extra = ('[module."//p:owner"]\nowns_ui_objects = true\nthird_party = ["%s"]\nallow = ["memcpy"]\n' % LVGL)
        _, got = self.rules(self.module(undefined=["lv_obj_clean"]), extra=policy_extra, others=[owner])
        self.assertEqual(got, [("third-party-lifetime-call", "lv_obj_clean")])

    def test_a_test_target_is_exempt_and_other_calls_and_types_are_fine(self):
        self.assertEqual(self.rules(self.module(kind="c_test", undefined=["lv_obj_delete"],
                                                stored=["object lv_obj_t"]))[1], [])
        self.assertEqual(self.rules(self.module(undefined=["lv_label_create"], stored=["member lv_label_t"]))[1], [])

    def test_a_library_without_lists_has_no_guarded_set(self):
        self.assertEqual(self.rules(self.module(undefined=["lv_obj_delete"]), lists=False)[1], [])

    def test_one_list_without_the_other_is_refused(self):
        directory = lvgl_dir(self)
        (directory / "lvgl" / "LIFETIME_TYPES").unlink()
        fdir = self.sub("facts")
        (fdir / "f.json").write_text(json.dumps(self.module()), encoding="utf-8")
        (self.tmp / "p.toml").write_text(GLOBAL + '[module."//p:widget"]\n', encoding="utf-8")
        outcome = run_rigor(["facts", "--gate", "symbols", "--facts", fdir, "--policy", self.tmp / "p.toml",
                             "--libc", self.tmp / "libc", "--out", self.tmp / "o.json", "--third-party", directory])
        self.assertExit(outcome, 2)

    def test_the_policy_flag_must_be_a_boolean(self):
        fdir = self.sub("facts")
        (fdir / "f.json").write_text(json.dumps(self.module()), encoding="utf-8")
        (self.tmp / "p.toml").write_text(GLOBAL + '[module."//p:widget"]\nowns_ui_objects = "yes"\n', encoding="utf-8")
        outcome = run_rigor(["facts", "--gate", "symbols", "--facts", fdir, "--policy", self.tmp / "p.toml",
                             "--libc", self.tmp / "libc", "--out", self.tmp / "o.json",
                             "--third-party", lvgl_dir(self)])
        self.assertExit(outcome, 2)


del test_facts
