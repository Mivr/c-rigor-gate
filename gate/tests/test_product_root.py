"""#402: the product under `<tree>/<cell>/`, beside the gate-owned scaffold root cell, and the one helper that turns a path
Buck2 hands an action into a product-relative one (`cscan.ProductRoot`).

Buck2 hands the compiler a source of a cell in a subdirectory by its path from the project root (`product/core/core.c`).
Every reader names it `core/core.c` through `ProductRoot.relative`: an exact match of the leading segment `<cell>` of a path
relative to the action's real working directory, never a substring and never a segment later in the path (the lesson of
#317, where a helper took the first `buck-out` anywhere). Anything else is refused, never passed through."""

import importlib.util
import json
import os
import subprocess
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

from rigor_lib import cells, cscan, mutants_gate, structure_scan
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_cscan import buck_out, mark
from tests.test_mutate_gen import function
from tests.test_structure_asts import CASES

SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
RULES = GATE_DIR.parent / "rules"
GEN_SPEC = importlib.util.spec_from_file_location("mutate_gen_402", GATE_DIR.parent / "mutate" / "gen.py")
gen = importlib.util.module_from_spec(GEN_SPEC)
GEN_SPEC.loader.exec_module(gen)

BASE = "/w"   # the action's working directory, its real project root
SYSTEM = "buck-out/v2/art/toolchains/0123456789abcdef/__sysroot__/tree/usr/include"
HEADER_TREE = "buck-out/v2/gen/product/0123456789abcdef/core/__core__/buck-headers/core/core.h"


def root(rendered="./product", cell="product", base=BASE):
    return cscan.ProductRoot(rendered, cell, base)


class CellRoot(unittest.TestCase):
    """The directory of the cell as Buck2 renders `ctx.label.cell_root`: the project root, or the cell's own name."""

    def test_the_project_root_and_the_cells_own_directory(self):
        for rendered, cell, parts in ((".", "root", ()), ("./product", "product", ("product",)),
                                      ("product", "product", ("product",)), ("./cn_x", "cn_x", ("cn_x",))):
            with self.subTest(rendered=rendered):
                self.assertEqual(cscan.ProductRoot(rendered, cell).parts, parts)

    def test_any_other_directory_is_refused(self):
        for rendered, cell in (("./gate", "product"), ("./gate/toolchains", "toolchains"), ("./a/product", "product"),
                               ("./product/x", "product"), ("/w/product", "product"), ("./", "product"), ("", "product"),
                               ("..", "product"), ("./productx", "product"), ("./Product", "product"), (None, "product"),
                               (".", ""), ("./product", None)):
            with self.subTest(rendered=rendered, cell=cell), self.assertRaises(ValueError):
                cscan.ProductRoot(rendered, cell)


class Relative(unittest.TestCase):
    def assert_refused(self, helper, *paths):
        for path in paths:
            with self.subTest(path=path), self.assertRaises(cscan.PathRefused):
                helper.relative(path)

    def test_the_cells_directory_is_taken_off_once(self):
        helper = root()
        for path, rest in (("product/core/core.c", "core/core.c"), ("product/x.c", "x.c"),
                           # a top-level directory named like the cell: stripped once, never twice
                           ("product/product/x.c", "product/x.c"), ("product/product/product/x.c", "product/product/x.c"),
                           # directories named like the gate, its scaffold or the output tree stay the product's
                           ("product/gate/rt/require.h", "gate/rt/require.h"), ("product/grade/x.c", "grade/x.c"),
                           ("product/project/x.c", "project/x.c"), ("product/core/buck-headers/x.h", "core/buck-headers/x.h"),
                           # the rest as the compiler spelled it (the root layout showed it so)
                           ("product/core/../util/util.h", "core/../util/util.h"), ("product/./x.c", "./x.c")):
            with self.subTest(path=path):
                self.assertEqual(helper.relative(path), rest)

    def test_a_decoy_segment_earlier_or_later_is_never_the_cell(self):
        self.assert_refused(root(), "core/product/x.c", "gate/product/x.c", "x/product/core/core.c", "core/core.c",
                            "buck-out/v2/gen/product/0123456789abcdef/x.c", "project/product/x.c", "./product/x.c")

    def test_a_segment_that_only_begins_or_ends_like_the_cell_is_not_it(self):
        self.assert_refused(root(), "productx/x.c", "product.c", "prod/x.c", "product-old/x.c", "Product/x.c",
                            "xproduct/x.c", "product\\x.c", " product/x.c")

    def test_a_path_that_leaves_the_cell_is_refused(self):
        self.assert_refused(root(), "product/../gate/rt/require.h", "product/core/../../gate/x.h",
                            "product/../product/x.c", "product/..", "product/x/..", "product/.", "product", "product/",
                            "product//x.c", "product/buck-out/v2/gen/gate/x.h")

    def test_absolute_paths(self):
        helper = root()
        self.assertEqual(helper.relative("/w/product/core/core.c"), "core/core.c")
        self.assert_refused(helper, "/etc/passwd", "/product/x.c", "/w/gate/x.c", "/w/../product/x.c", "/wx/product/x.c",
                            "/w", "/w/", "/w/product", "//w/product/x.c")

    def test_a_working_directory_reached_through_a_symlink(self):
        import tempfile
        with tempfile.TemporaryDirectory() as scratch:
            real = os.path.join(scratch, "real")
            os.makedirs(real)
            os.symlink(real, os.path.join(scratch, "link"))
            helper = root(base=os.path.join(scratch, "link"))
            self.assertEqual(helper.relative(os.path.join(scratch, "link", "product", "a.c")), "a.c")
            self.assertEqual(helper.relative(os.path.realpath(real) + "/product/a.c"), "a.c")
            self.assert_refused(helper, os.path.join(scratch, "product", "a.c"), os.path.join(scratch, "link"))

    def test_the_cell_at_the_project_root(self):
        helper = root(".", "root")
        self.assertEqual(helper.relative("core/core.c"), "core/core.c")
        self.assertEqual(helper.relative("/w/core/core.c"), "core/core.c")
        self.assert_refused(helper, "../x.c", "/etc/x.h", "buck-out/v2/gen/root/0123456789abcdef/x.h", ".", "")

    def test_what_is_no_path(self):
        self.assert_refused(root(), "", None, b"product/x.c", "product/x\0.c")


class Scanner(TempDirTestCase):
    """`cscan.Collector`: a fact names a source of the cell by its product-relative path, and stops on any other path."""

    def scan(self, text, rendered="./product", cell="product"):
        collector = cscan.Collector((SYSTEM,), (), (), cscan.OutputRoot(base=BASE), product_cell=cell,
                                    product_root=rendered)
        collector.scan(text)
        return collector.result()

    def test_facts_name_the_products_files_as_before(self):
        def text(cell):   # the same unit with the product at the project root (``) or in its cell's directory
            return (mark(cell + "core/core.c") + mark(SYSTEM + "/stdint.h", 1, " 1 3") + "typedef int x;\n"
                    + mark(cell + "core/core.c", 2, " 2") + "#pragma once\n" + mark(cell + "product/x.h", 1, " 1")
                    + "__attribute__((cold)) int f(void);\n" + mark(cell + "core/core.c", 3, " 2")
                    + "int g(void) { return 0; }\n" + mark(HEADER_TREE, 1, " 1") + "#pragma pack(1)\n")
        for rendered, cell, prefix in (("./product", "product", "product/"), (".", "root", "")):
            with self.subTest(cell=cell):
                facts = self.scan(text(prefix), rendered, cell)
                self.assertEqual(sorted((p["file"], p["line"]) for p in facts["pragmas"]),
                                 [("core/core.c", 2), ("core/core.h", 1)])
                self.assertEqual([(a["file"], a["name"]) for a in facts["attributes"]], [("product/x.h", "cold")])

    def test_a_marker_into_a_path_outside_the_cell_stops_the_scan(self):
        # what a forged GNU marker could say (the structure scanner and -Wgnu-line-marker refuse it first, #331)
        for path in ("gate/rt/require.h", "../gate/rt/require.h", "/etc/x.h", "product/../gate/rt/require.h",
                     "toolchains/x.h", "x/product/core.c", "productx/a.c"):
            with self.subTest(path=path), self.assertRaises(cscan.PathRefused):
                self.scan(mark("product/core/core.c") + "int a;\n" + mark(path, 1, " 1") + "int b;\n")

    def test_a_line_directive_is_never_mapped_into_the_product(self):
        # `#line` (a marker without flags) never moves the scan: the text stays the file the compiler is really in
        for name in ("gate/rt/require.h", "product/core/util.c", "../gate/x.h", "/etc/x.h", "core/core.c"):
            with self.subTest(name=name):
                facts = self.scan(mark("product/core/core.c") + "int a;\n" + mark(name, 9) + "#pragma pack(1)\n")
                self.assertEqual(facts["line_directives"], [{"name": name, "file": "core/core.c", "line": 3}])
                self.assertEqual([(p["file"], p["line"]) for p in facts["pragmas"]], [("core/core.c", 9)])

    def test_the_command_line_stops_on_a_path_outside_the_cell(self):
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        nm.chmod(0o755)
        for text, refused in ((mark("product/a.c") + "int a;\n", False), (mark("gate/a.c") + "int a;\n", True),
                              (mark("product/a.c") + mark("../x.h", 1, " 1") + "int b;\n", True)):
            pre = self.tmp / "a.i"
            pre.write_text(text, encoding="utf-8")
            out = buck_out(self.tmp, "facts.json")
            if (self.tmp / out).exists():
                (self.tmp / out).unlink()
            argv = [sys.executable, "-I", "-B", SCANNER, "--label", "//p:a", "--kind", "c_library", "--nm", str(nm),
                    "--gate-cell", "gate", "--product-cell", "product", "--product-root", "./product",
                    "--unit", "a.c.o", str(pre), str(pre), "--out", out]
            done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
            with self.subTest(text=text):
                self.assertEqual((done.returncode != 0, (self.tmp / out).exists()), (refused, not refused), done.stderr)
                if refused:
                    self.assertIn("is not under product/, the directory of the cell 'product'", done.stderr)
        for rendered in ("./gate", "/w/product", "./product/core"):
            argv[argv.index("--product-root") + 1] = rendered
            done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
            with self.subTest(rendered=rendered):
                self.assertNotEqual(done.returncode, 0)
                self.assertIn("cell root", done.stderr)


class StructureScanner(TempDirTestCase):
    def test_files_are_named_through_the_one_helper(self):
        files = structure_scan.Files([SYSTEM], output_root=cscan.OutputRoot(base=BASE), product_cell="product",
                                     product_root="./product")
        self.assertIs(type(files.product_root), cscan.ProductRoot)
        self.assertEqual([files.show(p) for p in ("product/core/core.c", "product/product/x.c", "/w/product/a/../b.c",
                                                   HEADER_TREE, "<scratch space>", SYSTEM + "/stdio.h")],
                         ["core/core.c", "product/x.c", "b.c", "core/core.h", "<scratch space>",
                          SYSTEM.replace("0123456789abcdef", "~") + "/stdio.h"])
        for path in ("gate/ctest/ctest.c", "../x.c", "/etc/x.h", "core/core.c"):
            with self.subTest(path=path), self.assertRaises(cscan.PathRefused):
                files.show(path)

    def test_the_unit_refuses_a_source_outside_the_cell(self):
        base = self.sub("w")
        (base / "gate").mkdir()
        (base / "gate" / "a.c").write_text("int a;\n", encoding="utf-8")
        files = structure_scan.Files([], output_root=cscan.OutputRoot(base=str(base)), product_cell="product",
                                     product_root="./product")
        with self.assertRaises(cscan.PathRefused):
            structure_scan.file_facts([str(base / "gate" / "a.c")], files)


    def test_static_function_keys_do_not_depend_on_the_cells_directory(self):
        """`static:FILE:NAME` (`definition_file`), the key policies and baselines use, names the file in the cell."""
        case = CASES["calls"]

        def facts(directory, rendered, cell):
            base = self.tmp / directory / "calls"
            base.mkdir(parents=True)
            for name, text in case["files"].items():
                (base / name).write_text(text, encoding="utf-8")
            files = structure_scan.Files([], output_root=cscan.OutputRoot(base=str(self.tmp)), product_cell=cell,
                                         product_root=rendered)
            ast = json.loads(case["ast"].replace("@D@", str(base)))
            return structure_scan.unit_facts("//calls:t", str(base / "SRC.c"), ast,
                                             case["includes"].replace("@D@", str(base)), files)

        at_root, in_cell = facts(".", ".", "root"), facts("product", "./product", "product")
        self.assertEqual(at_root, in_cell)
        keys = {call["to"] for f in in_cell["functions"] for call in f["calls"] if call["to"].startswith("static:")}
        self.assertEqual(keys, {"static:calls/SRC.c:sq"})


class Generator(unittest.TestCase):
    def names(self):
        return gen.file_names(cscan, root(), cscan.OutputRoot(base=BASE), [SYSTEM])

    def test_the_report_names_the_products_files_and_leaves_the_others(self):
        shown = self.names()
        self.assertEqual([shown(p) for p in ("product/core/core.c", "product/product/x.c", "/w/product/x.h",
                                             HEADER_TREE, "<built-in>", "<scratch space>", SYSTEM + "/stdio.h")],
                         ["core/core.c", "product/x.c", "x.h", HEADER_TREE, "<built-in>", "<scratch space>",
                          SYSTEM + "/stdio.h"])
        for path in ("gate/x.c", "core/core.c", "../product/x.c", "/usr/include/stdio.h", "product/../gate/x.h"):
            with self.subTest(path=path), self.assertRaises(cscan.PathRefused):
                shown(path)

    def test_ids_and_every_name_do_not_depend_on_the_cells_directory(self):
        data = b"int f(int a) { return a + 1; }\n"
        source = {"kind": "FunctionDecl", "name": "f", "loc": {"offset": 4, "file": "{main}", "line": 1, "tokLen": 1},
                  "range": {"begin": {"offset": 0, "tokLen": 3}, "end": {"offset": 30, "tokLen": 1}}, "inner": []}

        def report(main, shown):
            node = json.loads(json.dumps(source).replace("{main}", main))
            return gen.generate(main, data, {"inner": [node]}, shown=shown)

        at_root = report("core/a.c", gen.file_names(cscan, root(".", "root"), cscan.OutputRoot(base=BASE), []))
        in_cell = report("product/core/a.c", self.names())
        self.assertEqual(at_root, in_cell)
        self.assertEqual(in_cell["file"], "core/a.c")

    def at_root_and_in_cell(self, report):
        at_root = report("", gen.file_names(cscan, root(".", "root"), cscan.OutputRoot(base=BASE), ["sysinc"]))
        in_cell = report("product/", gen.file_names(cscan, root(), cscan.OutputRoot(base=BASE), ["sysinc"]))
        self.assertEqual(at_root, in_cell)
        return in_cell

    def test_a_function_skipped_from_a_product_header_names_the_header_in_the_cell(self):
        """`skipped[].file`: `mutants_gate.outside_product` decides by it whether `unmutated-function` applies."""
        data = b"int a(void) { return 1; }\n" + b" " * 200

        def report(prefix, shown):
            nodes = [function("h", 0, 30, prefix + "inc/p.h"), function("a", 0, 24, prefix + "a.c")]
            return gen.generate(prefix + "a.c", data, {"inner": nodes}, ["sysinc"], shown=shown)

        self.assertEqual(self.at_root_and_in_cell(report)["skipped"],
                         [{"name": "h", "file": "inc/p.h", "reason": "header"}])

    def test_a_macro_hidden_in_a_product_header_names_the_header_in_the_cell(self):
        """`hidden[].defined_in`, which `macro-hidden-code` findings carry (the real AST of fixtures/mutate/macros.c)."""
        fixtures = GATE_DIR / "tests" / "fixtures" / "mutate"
        data, text = (fixtures / "macros.c").read_bytes(), (fixtures / "macros.ast.json").read_text(encoding="utf-8")

        def report(prefix, shown):
            ast = json.loads(text.replace('"file": "macros.c"', '"file": "%smacros.c"' % prefix)
                             .replace('"file": "./inc/prod.h"', '"file": "%s./inc/prod.h"' % prefix))
            return gen.generate(prefix + "macros.c", data, ast, ["sysinc"], shown=shown)

        hidden = {h["function"]: h["defined_in"] for h in self.at_root_and_in_cell(report)["hidden"]}
        self.assertEqual((hidden["header_macro"], hidden["backdoor"]), ("./inc/prod.h", "macros.c"))


class DirectoryNames(unittest.TestCase):
    """#412: whether a header is the product's is decided by where the build put it, never by a directory name. The
    generator names a header of the module's cell by its product-relative path, and `rigor mutants` reports a function
    defined there as `unmutated-function` whatever the product's top-level directory is called; a header of the gate's
    third-party tree (the gate cell of the output root) stays skipped."""

    VENDOR = "buck-out/v2/art/gate/third_party/mbedtls/__mbedtls_headers__/65eb23d4c25a5c9c/buck-headers/psa/crypto_struct.h"

    def skipped(self, top):
        data = b"int a(void) { return 1; }\n" + b" " * 200
        lib = "product/%s/lib/" % top
        nodes = [function("own", 0, 30, lib + "inline.h"), function("vendor", 0, 30, self.VENDOR),
                 function("a", 0, 24, lib + "a.c")]
        shown = gen.file_names(cscan, root(), cscan.OutputRoot(base=BASE), [SYSTEM])
        return gen.generate(lib + "a.c", data, {"inner": nodes}, [SYSTEM], shown=shown)["skipped"]

    def test_a_product_header_is_reported_under_any_directory_and_the_gates_is_not(self):
        for top in ("lib", "external", "third_party"):
            with self.subTest(top=top):
                skipped = self.skipped(top)
                self.assertEqual(skipped, [{"name": "own", "file": top + "/lib/inline.h", "reason": "header"},
                                           {"name": "vendor", "file": self.VENDOR, "reason": "header"}])
                source = SimpleNamespace(file=top + "/lib/a.c",
                                         skipped=[(s["name"], s["file"], s["reason"]) for s in skipped])
                report = SimpleNamespace(label="//%s/lib:lib" % top, sources=[source])
                found = mutants_gate.skipped_findings(report, "product")
                self.assertEqual([(f["rule"], f["function"], f["file"]) for f in found],
                                 [("unmutated-function", "own", top + "/lib/inline.h")])

    def test_no_directory_name_decides(self):
        packages = mutants_gate.product_packages(["//core:core"])
        for top in ("external", "third_party", "prelude", "toolchains", "gate", "buck-headers"):
            with self.subTest(top=top):
                self.assertFalse(mutants_gate.outside_product(top + "/x/y.h", packages, "product"))
                tree = "buck-out/v2/art/product/%s/x/__x__/0123abcd/buck-headers/%s/x/y.h" % (top, top)
                self.assertFalse(mutants_gate.outside_product(tree, mutants_gate.product_packages(["//%s/x:x" % top]),
                                                              "product"))
        self.assertTrue(mutants_gate.outside_product(self.VENDOR, packages, "product"))


class Layout(TempDirTestCase):
    def test_reserved_names(self):
        for name in ("project", "grade", "cache", "gate", "toolchains", "prelude", "none"):
            with self.subTest(name=name), self.assertRaises(InternalError):
                cells.checked(name)
        self.assertEqual(cells.SCAFFOLD, "project")


class Rules(unittest.TestCase):
    """Every rule that hands a scanner the sources of a cell hands it that cell's directory as Buck2 renders it."""

    def test_every_reader_is_told_the_cell_root_by_buck2(self):
        facts = (RULES / "facts.bzl").read_text(encoding="utf-8")
        self.assertEqual(facts.count('"--product-root",\n        ctx.label.cell_root,'), 3)   # cscan, calls, inert run
        structure = (RULES / "structure.bzl").read_text(encoding="utf-8")
        self.assertEqual(structure.count('"--product-root",'), 2)
        self.assertEqual(structure.count("ctx.attrs.module.label.cell_root,"), 2)
        self.assertIn('join.add("--src", src)', structure)   # a path Buck2 hands, read through the helper too
        mutate = (RULES / "mutate.bzl").read_text(encoding="utf-8")
        self.assertIn('"--product-root",\n                ctx.attrs.module.label.cell_root,', mutate)
        self.assertIn('"_cscan": attrs.source(default = "gate//gate/rigor_lib:cscan.py")', mutate)
        catalog = (RULES / "catalog.bzl").read_text(encoding="utf-8")
        self.assertIn('"--product-cell",\n        ctx.label.cell,\n        "--product-root",\n        ctx.label.cell_root,',
                      catalog)
        self.assertIn('"_cscan": attrs.source(default = "gate//gate/rigor_lib:cscan.py")', catalog)

    def test_the_fuzz_judge_is_told_the_grading_trees_cell_root(self):
        planner = (GATE_DIR / "rigor_lib" / "grade_fuzz.py").read_text(encoding="utf-8")
        self.assertEqual(planner.count('"product_cell": g.product_cell'), 2)   # both plans the judge can be given
        judge = (GATE_DIR / "rigor_lib" / "fuzz_gate.py").read_text(encoding="utf-8")
        self.assertIn('cell = plan["product_cell"]', judge)
        self.assertIn("cell, cells.cell_root(cell)))", judge)
        self.assertEqual(cells.cell_root("product"), "./product")

    def test_no_reader_keeps_a_copy_of_the_helper(self):
        # the strip lives in `cscan.ProductRoot.relative` only; the other readers take the class from the scanner module
        for path in ("gate/rigor_lib/structure_scan.py", "gate/rigor_lib/facts_modes.py", "gate/rigor_lib/facts_inert.py",
                     "mutate/gen.py", "gate/rigor_lib/mutants_gate.py", "gate/rigor_lib/po2c.py",
                     "gate/rigor_lib/fuzz_gate.py"):
            text = (GATE_DIR.parent / path).read_text(encoding="utf-8")
            with self.subTest(path=path):
                self.assertNotIn("class ProductRoot", text)
                self.assertNotIn("def relative(", text)
        self.assertEqual(Path(SCANNER).read_text(encoding="utf-8").count("class ProductRoot"), 1)


if __name__ == "__main__":
    unittest.main()
