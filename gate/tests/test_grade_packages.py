"""#362: the gate's generated packages live in the scaffold cell (`grade/<cell>/`), never in the product's directory, and a
grade writes nothing into the product's directory after `assemble` (`grade_context.require_unwritten`)."""

import os
import re
import unittest
from unittest import mock

import json
from types import SimpleNamespace

from rigor_lib import cells, grade, grade_context, grade_mutants, grade_oracle, grade_packages, grade_tree
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase

RULES = GATE_DIR.parent / "rules"


class Labels(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.tree = str(self.sub("tree"))
        grade_context.set_tree_cell(self.tree, "cn_x")

    def test_a_generated_label_is_handed_to_buck2_in_the_scaffold(self):
        self.assertEqual(grade_packages.label("//gate-mutants:m_x", self.tree), "project//grade/cn_x/gate-mutants:m_x")
        self.assertEqual(grade_packages.label("//gate-perf/...", self.tree), "project//grade/cn_x/gate-perf/...")
        self.assertEqual(grade_packages.label("//gate-structure:s", self.tree), "project//grade/cn_x/gate-structure:s")
        self.assertEqual(cells.grade_root(), "project//grade")

    def test_nothing_but_a_generated_label_is_translated(self):
        for text in ("//core:core", "root//gate-perf:x", "cn_x//gate-perf:x", "//gate-perfx:y", "gate//gate-perf:x",
                     "//gate-mutants-2:x", "gate-perf:x", None):
            with self.subTest(text=text), self.assertRaises(InternalError):
                grade_packages.label(text, self.tree)

    def test_what_buck2_prints_of_a_shown_package_is_written_as_results_write_it(self):
        out = ('project//grade/cn_x/gate-perf:lookup\nproject//grade/cn_x/gate-mutants:m [perf]\n'
               '"project//grade/cn_x/gate-perf/perf/a.c"\nproject//grade/cn_x/gate-oracle:replay\n')
        self.assertEqual(grade_packages.shown(out, self.tree), 'root//gate-perf:lookup\nroot//gate-mutants:m [perf]\n'
                         '"root//gate-perf/perf/a.c"\nroot//gate-oracle:replay\n')

    def test_another_grade_the_structure_package_and_a_longer_word_stay_as_they_are(self):
        for text in ("project//grade/other/gate-perf:x", "project//grade/cn_x/gate-structure:s",
                     "xproject//grade/cn_x/gate-perf:x", "project//grade/cn_x/gate-perfx:y", "root//gate-perf:x",
                     "buck-out/v2/gen/project/0/grade/cn_x/gate-perf/x"):
            with self.subTest(text=text):
                self.assertEqual(grade_packages.shown(text, self.tree), text)

    def test_the_replayer_is_named_in_the_product_cell(self):
        self.assertEqual(grade_oracle.replayer_label("//rp:replay", self.tree), "cn_x//rp:replay")
        self.assertEqual(grade_oracle.replayer_label("gate//x:y", self.tree), "gate//x:y")


class PerfLayout(TempDirTestCase):
    """The perf binaries of `gate-perf` enter the mutants layout while the package exists, named as before #362."""

    def layout(self, written):
        tree = str(self.sub("tree"))
        grade_context.set_tree_cell(tree, "cn_x")
        if written:
            grade_packages.write(tree, "gate-perf", [("BUCK", b"")])
        asked = []

        def fake_buck(_, args):
            asked.append(args[1])
            if args[1].startswith("kind('^(cxx_library"):
                found = {"root//json:json": {"deps": []}, "root//json:json_mutsrc": {"srcs": ["root//json/json.c"]}}
                if written:
                    found["project//grade/cn_x/gate-perf:lookup"] = {
                        "deps": ["root//json:json", "gate//ctest:perf"], "srcs": ["project//grade/cn_x/gate-perf/perf/a.c"]}
                return 0, json.dumps(found), ""
            if args[1].startswith("kind(cxx_binary"):
                return 0, "project//grade/cn_x/gate-perf:lookup\n" if written else "", ""
            if args[1].startswith("kind('^(cxx_library|prebuilt_cxx_library)$', set("):
                return 0, json.dumps({"gate//ctest:perf": {"deps": []}}), ""
            return 0, "{}", ""
        with mock.patch.object(grade_mutants.grade_build, "run_buck", side_effect=fake_buck):
            return grade_mutants.read_layout(SimpleNamespace(tree=tree)), asked

    def test_the_package_is_queried_in_the_scaffold_and_its_labels_read_as_before(self):
        layout, asked = self.layout(True)
        self.assertIn("kind(cxx_binary, //... + project//grade/cn_x/gate-perf/...)", asked)
        self.assertEqual(layout.binaries, frozenset({"//gate-perf:lookup"}))
        self.assertEqual(layout.links["//gate-perf:lookup"], ("//json:json", "gate//ctest:perf"))
        self.assertEqual(layout.libs, frozenset({"//json:json"}))

    def test_without_the_package_only_the_product_is_queried(self):
        layout, asked = self.layout(False)
        self.assertIn("kind(cxx_binary, //...)", asked)
        self.assertFalse(any("grade" in query for query in asked))
        self.assertEqual(layout.binaries, frozenset())


class Writing(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.tree = self.sub("tree")
        grade_context.set_tree_cell(str(self.tree), "product")
        self.product = self.sub("tree/product")

    def test_a_package_is_written_under_grade_of_its_cell_only(self):
        shas = grade_packages.write(str(self.tree), "gate-perf", [("BUCK", b"x"), ("perf/a.c", b"y")])
        self.assertEqual(set(shas), {"BUCK", "perf/a.c"})
        self.assertEqual((self.tree / "grade" / "product" / "gate-perf" / "perf" / "a.c").read_bytes(), b"y")
        self.assertEqual(os.listdir(str(self.product)), [])
        self.assertTrue(grade_packages.exists(str(self.tree), "gate-perf"))
        grade_packages.remove(str(self.tree), "gate-perf")
        self.assertFalse(grade_packages.exists(str(self.tree), "gate-perf"))

    def test_a_product_directory_of_a_shown_name_is_refused(self):
        """Results name these packages' targets `//gate-perf:x`, as the product's own packages are named: a product
        directory of that name would be spelled like the gate's (exit 2, as before #362)."""
        for package in grade_packages.SHOWN:
            with self.subTest(package=package):
                (self.product / package).mkdir()
                with self.assertRaises(InternalError):
                    grade_packages.write(str(self.tree), package, [("BUCK", b"")])
                self.assertFalse((self.tree / "grade" / "product" / package).exists())
                (self.product / package).rmdir()

    def test_an_existing_package_an_unknown_name_and_a_package_without_build_file_are_refused(self):
        grade_packages.write(str(self.tree), "gate-oracle", [("BUCK", b"")])
        for package, files in (("gate-oracle", [("BUCK", b"")]), ("gate-other", [("BUCK", b"")]),
                               ("gate-mutants", [("x", b"")]), ("../product", [("BUCK", b"")])):
            with self.subTest(package=package), self.assertRaises(InternalError):
                grade_packages.write(str(self.tree), package, files)
        self.assertEqual(os.listdir(str(self.product)), [])


class NoWrite(TempDirTestCase):
    """`require_unwritten`: the product's directory of a tree is exactly what `assemble` wrote, at the end of a grade."""

    def setUp(self):
        super().setUp()
        self.tree = str(self.sub("tree"))
        grade_context.set_tree_cell(self.tree, "product")
        product = os.path.join(self.tree, "product")
        manifest = {path: grade_tree.write_file(product, path, data, 0o644)
                    for path, data in (("core/BUCK", b"c_library(name = 'core')\n"), ("core/core.c", b"int x;\n"))}
        grade_context.record_product_files(self.tree, manifest)
        self.product = product

    def path(self, relative):
        return os.path.join(self.product, relative)

    def tick(self, relative):
        """Wait, on the file system's own clock, until a write gets another ctime than `relative` has now (the kernel's
        timestamps can be coarser than a test is fast). Not a retry: the write the test makes comes after this."""
        before = os.lstat(self.path(relative)).st_ctime_ns
        probe = str(self.tmp / "probe")
        while True:
            with open(probe, "wb"):
                pass
            if os.lstat(probe).st_ctime_ns != before:
                return

    def test_an_untouched_tree_passes(self):
        self.assertEqual(grade_context.product_writes(self.tree), [])
        grade_context.require_unwritten(self.tree)

    def test_a_rewrite_with_the_same_bytes_is_a_write(self):
        """The bytes put back (as `structure` did before #362) still count: the file's ctime moved."""
        with open(self.path("core/BUCK"), "rb") as handle:
            data = handle.read()
        self.tick("core/BUCK")
        with open(self.path("core/BUCK"), "wb") as handle:
            handle.write(data + b"c_structure()\n")
        with open(self.path("core/BUCK"), "wb") as handle:
            handle.write(data)
        self.assertEqual(grade_context.product_writes(self.tree), ["core/BUCK"])
        with self.assertRaisesRegex(InternalError, "core/BUCK"):
            grade_context.require_unwritten(self.tree)

    def test_a_new_file_a_new_directory_a_gone_file_and_a_chmod_are_writes(self):
        with open(self.path("PACKAGE"), "w") as handle:
            handle.write("package(visibility = ['PUBLIC'])\n")
        os.makedirs(self.path("gate-mutants"))
        os.unlink(self.path("core/core.c"))
        self.assertEqual(grade_context.product_writes(self.tree), ["PACKAGE", "core/core.c", "gate-mutants"])
        grade_context.record_product_files(self.tree, {"core/BUCK": grade_tree.jsonio.sha256_hex(
            b"c_library(name = 'core')\n")})
        os.unlink(self.path("PACKAGE"))
        os.rmdir(self.path("gate-mutants"))
        self.assertEqual(grade_context.product_writes(self.tree), [])
        self.tick("core/BUCK")
        os.chmod(self.path("core/BUCK"), 0o600)
        self.assertEqual(grade_context.product_writes(self.tree), ["core/BUCK"])

    def test_a_replaced_file_is_a_write(self):
        os.rename(self.path("core/core.c"), self.path("core/old"))
        with open(self.path("core/core.c"), "wb") as handle:
            handle.write(b"int x;\n")
        os.unlink(self.path("core/old"))
        self.assertEqual(grade_context.product_writes(self.tree), ["core/core.c"])

    def test_a_tree_this_process_did_not_assemble_is_not_judged(self):
        other = str(self.sub("other"))
        self.assertEqual(grade_context.product_writes(other), [])

    def test_the_grade_checks_both_trees_after_it_stopped_their_daemons(self):
        """`grade.run` asks after the verdict was written, so a write is exit 2 and the verdict stays unsigned."""
        text = (GATE_DIR / "rigor_lib" / "grade.py").read_text(encoding="utf-8")
        self.assertIn("        grade_context.require_stopped(tree, left[tree])   # #357: exit 2, the verdict left unsigned\n"
                      "        grade_context.require_unwritten(tree)", text)
        self.assertIn("    grade_context.record_product_files(tree, manifest)\n",
                      (GATE_DIR / "rigor_lib" / "grade_steps.py").read_text(encoding="utf-8"))
        self.assertTrue(callable(grade.run))


def _functions(text):
    """{name: body} of the top-level `def`s of a Starlark file."""
    parts = re.split(r"^def ", text, flags=re.MULTILINE)
    return {part.split("(", 1)[0]: part for part in parts[1:]}


class Rules(unittest.TestCase):
    """What the rules must hold for the generated packages to stay out of the product's directory."""

    def setUp(self):
        self.c = _functions((RULES / "c.bzl").read_text(encoding="utf-8"))

    def test_every_module_kind_has_its_sources_for_c_structure(self):
        """The new `CSources` provider covers every module kind of rules/c.bzl: every macro that defines facts also
        defines `<name>_csrc`, and `c_structure` reads nothing else."""
        modules = [name for name, body in self.c.items() if re.search(r"(?<![a-z_])(_facts|c_android_facts)\(", body)
                   and name != "_facts"]
        self.assertEqual(sorted(modules), ["c_android_so", "c_binary", "c_catalog", "c_embed", "c_enum", "c_fuzz",
                                           "c_library", "c_sim", "c_test"])
        for name in modules:
            with self.subTest(macro=name):
                self.assertRegex(self.c[name], r"\n    _sources\(name, ")
        self.assertIn('csrc(name = name + "_csrc", srcs = srcs, headers = headers, visibility = grade_visibility([]))',
                      self.c["_sources"])
        structure = (RULES / "structure.bzl").read_text(encoding="utf-8")
        self.assertIn('"sources": attrs.dep(providers = [CSources]),', structure)
        self.assertNotIn("ctx.attrs.srcs", structure.split("def _structure_impl", 1)[1])
        self.assertNotIn("ctx.attrs.headers", structure.split("def _structure_impl", 1)[1])

    def test_every_target_a_generated_package_builds_is_visible_to_it_as_before(self):
        """No PACKAGE file in the product's directory makes them visible (#362): the macros add the grade's own, as much as
        that file gave before. A library keeps what its own `visibility` says (Buck2 takes `[]` as given, so the file
        never opened one), and sees `gate-structure`, whose targets lay in the module's own package; a target that names
        no visibility was public through the file."""
        for name in ("c_library", "c_catalog", "c_embed", "c_enum"):
            with self.subTest(macro=name):
                self.assertIn("visibility = visibility + grade_visibility(visibility),", self.c[name])
        for name in ("c_binary", "c_test", "c_fuzz", "c_sim"):
            with self.subTest(macro=name):
                self.assertIn("visibility = grade_visibility(),", self.c[name])
        self.assertIn("visibility = grade_visibility([]),", self.c["c_android_so"])   # its `__lib`: `[]` before
        self.assertIn("visibility = generated_visibility(),", self.c["c_perf"])
        rules = _functions((RULES / "grade_packages.bzl").read_text(encoding="utf-8"))["grade_visibility"]
        self.assertIn('    if visibility == None:\n        return [mount + "/..."]\n'
                      '    added = [mount + "/" + _STRUCTURE + "/...", mount + "/" + _EVIDENCE + "/..."]\n', rules)

    def test_what_stage_e1_builds_in_another_mode_is_visible_to_gate_evidence(self):
        """#364: the graph engine builds a target in another mode than release through a `rigor_evidence` target of
        `gate-evidence` (a transition), where the in-process engine names it on the command line. Every such target
        (the facts twins, the results, a c_android_so's facts, `.so` and APK check, and its structure target) is
        visible to that package, and to nothing more of the product's."""
        self.assertIn("            target_compatible_with = mode,\n            visibility = grade_visibility([]),\n",
                      self.c["_facts"])
        self.assertIn("visibility = grade_visibility([]),", self.c["c_test"].split("ctest_results(", 1)[1])
        android = self.c["c_android_so"]
        self.assertIn("visibility = visibility + grade_visibility(visibility),", android.split("android_so(", 1)[1])
        self.assertIn("visibility = grade_visibility([]),", android.split("c_android_facts(", 1)[1])
        self.assertIn("visibility = grade_visibility([]),", self.c["c_apk"].split("apk_check(", 1)[1])
        structure = (RULES / "structure.bzl").read_text(encoding="utf-8")
        self.assertIn("        visibility = generated_visibility(),\n", structure.split("def c_android_structure", 1)[1])
        self.assertIn('_EVIDENCE = "gate-evidence"', (RULES / "grade_packages.bzl").read_text(encoding="utf-8"))
        self.assertEqual(grade_packages.EVIDENCE, "gate-evidence")

    def test_the_rules_and_the_driver_agree_on_the_directory(self):
        text = (RULES / "grade_packages.bzl").read_text(encoding="utf-8")
        self.assertIn('read_root_config("rigor", "grade_root", "")', text)
        self.assertEqual(grade_tree.generated_buckconfig(b"[buck2_re_client]\n[http]\n", "cn_x").decode().count(
            "  grade_root = %s\n" % cells.grade_root()), 1)
        self.assertEqual(cells.GRADE, "grade")
        self.assertIn(cells.GRADE, cells.RESERVED)

    def test_the_macros_of_a_generated_package_read_its_labels_as_before(self):
        self.assertIn("    module = product_label(module)\n", self.c["c_mutants"])
        for text in ("test_targets = [product_label(t) for t in tests],", "perf = [generated_label(p) for p in perf],",
                     "deps = [product_label(d) for d in deps],", "grade_root = grade_root(),"):
            with self.subTest(text=text):
                self.assertIn(text, self.c["c_mutants"])
        self.assertIn('deps = [product_label(module)] + [product_label(d) for d in deps] + ["gate//ctest:perf"],',
                      self.c["c_perf"])
        mutate = (RULES / "mutate.bzl").read_text(encoding="utf-8")
        self.assertIn("    return label_text(label, ctx.attrs.module.label.cell, ctx.attrs.grade_root)\n", mutate)
        self.assertEqual(mutate.count("_label_text(ctx, "), 2)


class NoPackageFile(unittest.TestCase):
    def test_no_driver_module_writes_a_package_file(self):
        """The PACKAGE file the gate wrote into the product's directory before #362 is gone with the packages."""
        for name in sorted(os.listdir(GATE_DIR / "rigor_lib")):
            if name.endswith(".py"):
                with self.subTest(module=name):
                    text = (GATE_DIR / "rigor_lib" / name).read_text(encoding="utf-8")
                    self.assertNotIn("PACKAGE_FILE", text)
                    self.assertNotIn('package(visibility', text)


if __name__ == "__main__":
    unittest.main()
