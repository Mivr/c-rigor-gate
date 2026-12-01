"""#317: whether code is the gate's own is decided only by where the build really put it (the action's real output
root, `cscan.OutputRoot`) and by the cell the gate's rule resolved its own targets to (`cscan.bind_label`), never by a
path or label spelling. #324 closes the rest: the `//ctest:` and `//third_party/` spellings of `structure` and
`facts_third_party`, the first-`buck-out` split of `mutants_gate`, and a GNU line marker the compiler did not write."""

import json
import os
import re
import subprocess
import sys
import types
import unittest

from rigor_lib import cscan, facts_rt, facts_third_party, mutants_gate, product_layout, structure, structure_scan
from tests.helpers import GATE_DIR, TempDirTestCase, read_json, run_rigor
from tests.test_cscan import ROOT, buck_out, mark
from tests.test_facts import CTEST, LIBC, POLICY, facts, unit

HASH = "0123456789abcdef"
REAL_GATE = "buck-out/v2/gen/gate/%s/rt/__require__/buck-headers/rt/require.h" % HASH
# A product file read at its own path, under directories spelled like Buck2's output layout.
SPOOF_SOURCE = "core/buck-out/v2/gen/gate/x.c"
SPOOF_HEADER = "core/buck-out/v2/gen/gate/%s/rt/__require__/buck-headers/rt/require.h" % HASH
GATE_MARKER = "/gate/rt/__require__/"
TRAP = "static inline void rigor_require(_Bool c) {\n    if (!c) {\n        __builtin_trap();\n    }\n}\n"
SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
STRUCTURE = str(GATE_DIR / "rigor_lib" / "structure_scan.py")
REPO = GATE_DIR.parent
TP_FACTS = str(REPO / "third_party" / "tp_facts.py")


def traps(header):
    """The `gate` flags of the trap facts when a.c includes `header` holding the guard's body."""
    collector = cscan.Collector((ROOT,), (), [GATE_MARKER], product_cell="root", product_root=".")
    collector.scan(mark("a.c") + mark(header, 1, " 1") + TRAP + mark("a.c", 2, " 2") + "int f(void) { return 1; }\n")
    return [i["gate"] for i in collector.result()["identifiers"] if i["name"] == "__builtin_trap"]


class OutputLayout(unittest.TestCase):
    def test_a_product_path_with_a_buck_out_segment_is_not_the_gates(self):
        # spoof 1: the first `buck-out` of the path used to be taken as the real one
        for path in (SPOOF_SOURCE, SPOOF_HEADER, "/work/tree/" + SPOOF_HEADER, "x/buck-out/v2/art/gate/a/b.h"):
            with self.subTest(path=path):
                self.assertIsNone(cscan.output_tree(path))
                self.assertFalse(cscan.is_gate_path(path, "root"))
                self.assertFalse(cscan.is_gate_path(path, "root", [GATE_MARKER]))
        self.assertIsNone(cscan.vendor_tail("core/buck-out/v2/art/gate/third_party/x.h", ["/art/gate/third_party/"]))
        self.assertTrue(cscan.is_gate_path(REAL_GATE, "root"))

    def test_the_trap_in_a_spoofed_header_gets_no_gate_flag(self):
        self.assertEqual(traps(SPOOF_HEADER), [False])
        self.assertEqual(traps(REAL_GATE), [True])

    def test_the_structure_scanners_gate_headers_use_the_same_walk(self):
        # `structure_scan.Files.is_gate` (#47) is `cscan.is_gate_path` under the same root, not a copy of the old walk
        files = structure_scan.Files([], [], [GATE_MARKER], product_cell="root", product_root=".")
        for path in (SPOOF_SOURCE, SPOOF_HEADER, "/work/tree/" + SPOOF_HEADER):
            with self.subTest(path=path):
                self.assertFalse(files.is_gate(path))
        self.assertTrue(files.is_gate(REAL_GATE))
        base = "/srv/buck-out/v2/gen/gate/work"
        files = structure_scan.Files([], [], [], output_root=cscan.OutputRoot("v2", base), product_cell="root", product_root=".")
        self.assertFalse(files.is_gate(base + "/buck-out/v2/gen/root/%s/core/__core__/buck-headers/core/x.h" % HASH))
        self.assertTrue(files.is_gate(base + "/" + REAL_GATE))

    def test_a_decoy_buck_out_earlier_in_the_path(self):
        # The project root itself sits under directories spelled like an output tree of the gate's cell. Only the
        # root the action really has (its working directory) counts: the product's header stays the product's.
        base = "/srv/buck-out/v2/gen/gate/work"
        root = cscan.OutputRoot("v2", base)
        product = base + "/buck-out/v2/gen/root/%s/core/__core__/buck-headers/core/x.h" % HASH
        self.assertEqual(cscan.output_tree(product, root)[:2], ("gen", "root"))
        self.assertFalse(cscan.is_gate_path(product, "root", (), root))
        self.assertTrue(cscan.is_gate_path(base + "/" + REAL_GATE, "root", (), root))
        self.assertTrue(cscan.is_gate_path(REAL_GATE, "root", (), root))   # relative to the working directory
        self.assertIsNone(cscan.output_tree("/srv/buck-out/v2/gen/gate/x.h", root))
        decoy = "buck-out/v2/gen/root/%s/core/buck-out/v2/gen/gate/x.h" % HASH   # a later one, inside the real tree
        self.assertEqual(cscan.output_tree(decoy, root)[:2], ("gen", "root"))

    def test_the_root_comes_from_the_actions_own_output(self):
        root = cscan.OutputRoot.of_output("buck-out/v3/gen/root/%s/p/__a_facts__/facts.json" % HASH, "/w")
        self.assertEqual(root.version, "v3")
        self.assertIsNone(root.tree(REAL_GATE))   # another version's tree is not this action's
        self.assertEqual(root.tree(REAL_GATE.replace("/v2/", "/v3/"))[:2], ("gen", "gate"))
        for out in ("/w/buck-out/v2/gen/root/x/f.json", "core/buck-out/v2/gen/root/x/f.json", "buck-out/v2/tmp/x/f",
                    "buck-out/v2/gen", "facts.json", "buck-out/../buck-out/v2/x/y/z"):
            with self.subTest(out=out):
                with self.assertRaises(ValueError):
                    cscan.OutputRoot.of_output(out)

    def test_an_unexpected_layout_after_the_root_is_the_products(self):
        root = cscan.OutputRoot("v2", "/w")
        for path in ("buck-out/v2/tmp/gate/x/y.h", "buck-out/v2/gen", "buck-out/v2/gen/gate", "buck-out/x/v2/gen/gate/a/b.h"):
            with self.subTest(path=path):
                self.assertIsNone(root.tree(path))


class Scanners(TempDirTestCase):
    def cscan(self, label, deps, gate_cell, out=None):
        pre = self.tmp / "a.i"
        pre.write_text(mark("a.c") + "int f(void) { return 0; }\n", encoding="utf-8")
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nprintf 'f T 0 0\\n'\n", encoding="utf-8")
        nm.chmod(0o755)
        out = buck_out(self.tmp, "facts.json") if out is None else out
        argv = [sys.executable, "-I", "-B", SCANNER, "--label", label, "--kind", "c_library", "--nm", str(nm),
                "--gate-cell", gate_cell, "--product-cell", "root", "--product-root", ".", "--unit", "a.c.o", str(pre), str(pre), "--out", str(out)]
        for dep in deps:
            argv += ["--dep", dep]
        done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        return done, (json.loads((self.tmp / out).read_text()) if done.returncode == 0 else None)

    def test_the_scanner_refuses_an_output_outside_buck_out(self):
        done, _ = self.cscan("//p:a", [], "gate", out=self.tmp / "o.json")
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("not a Buck2 output path", done.stderr)
        self.assertFalse((self.tmp / "o.json").exists())

    def test_the_facts_scanner_binds_labels_to_the_cell_it_is_given(self):
        # the gate is the root cell (its selftests): its own target prints `//rt:require`
        _, doc = self.cscan("//rt:require", ["//rt:require", "//p:b"], "root")
        self.assertEqual((doc["label"], doc["deps"]), (facts_rt.LABEL, ["//p:b", facts_rt.LABEL]))
        # a product grade: the gate is the cell `gate`; the product's own `//rt:require` keeps its spelling
        _, doc = self.cscan("//rt:require", ["//rt:require", "gate//rt:require"], "gate")
        self.assertEqual((doc["label"], doc["deps"]), ("//rt:require", ["//rt:require", facts_rt.LABEL]))

    def test_the_structure_scanner_binds_alike(self):
        unit_file = self.tmp / "u.json"
        unit_file.write_text('{"src": "p/a.c"}', encoding="utf-8")
        found = {}
        for cell in ("root", "gate"):
            out = buck_out(self.tmp, "s-%s.json" % cell)   # relative to the working directory, as Buck2 hands it (#402)
            done = subprocess.run([sys.executable, "-I", "-B", STRUCTURE, "combine", "--cscan", SCANNER, "--gate-cell",
                                   cell, "--product-cell", "root", "--product-root", ".", "--label", "//p:a", "--kind", "c_library", "--dep", "//rt:require",
                                   "--src", "p/a.c", "--out", out, str(unit_file)],
                                  capture_output=True, text=True, timeout=60, cwd=self.tmp)
            self.assertEqual(done.returncode, 0, done.stderr)
            found[cell] = json.loads((self.tmp / out).read_text())["deps"]
        self.assertEqual(found, {"root": [facts_rt.LABEL], "gate": ["//rt:require"]})


class LabelBinding(unittest.TestCase):
    def test_when_the_gate_is_the_root_cell(self):
        self.assertEqual(cscan.bind_label("//rt:require", "root", "root"), facts_rt.LABEL)
        for label in ("//rt:require2", "//rt:other", "//selftest/require_product:table", "//ctest:x"):
            with self.subTest(label=label):
                self.assertEqual(cscan.bind_label(label, "root", "root"), label)

    def test_when_the_gate_is_not_the_root_cell(self):
        self.assertEqual(cscan.bind_label("gate//rt:require", "gate", "root"), facts_rt.LABEL)
        for label in ("//rt:require", "toolchains//rt:require", "//core:core", "prelude//rt:require"):
            with self.subTest(label=label):
                self.assertEqual(cscan.bind_label(label, "gate", "root"), label)
                self.assertFalse(facts_rt.is_require(cscan.bind_label(label, "gate", "root")))

    def test_no_cell_binds_nothing(self):
        self.assertEqual(cscan.bind_label("//rt:require", "", "root"), "//rt:require")

    def test_the_scanner_and_the_decisions_name_the_same_targets(self):
        # T069 adds `rt:conv` next to `rt:require`: both lists name the same targets, nothing else
        self.assertEqual(sorted(cscan.GATE_SPELLING + "//" + target for target in cscan.GATE_TARGETS),
                         sorted(facts_rt.LABELS))
        self.assertIn(facts_rt.LABEL, facts_rt.LABELS)

    def test_a_product_package_spelled_like_the_gates_is_not_the_gates(self):
        # spoof 2: `//rt:require` used to be read as the gate's whatever the cell
        self.assertFalse(facts_rt.is_require("//rt:require"))
        self.assertTrue(facts_rt.is_require(facts_rt.LABEL))


class ProductPackage(TempDirTestCase):
    """The decision on hand-made facts of a product grade: a product package `//rt:require` is judged like any other."""

    def semantic(self, targets, code):
        fdir = self.sub("facts")
        for index, document in enumerate(targets):
            (fdir / ("f%d.json" % index)).write_text(json.dumps(document), encoding="utf-8")
        policy = self.tmp / "policy.toml"
        policy.write_text(POLICY + '[module."//rt:require"]\n', encoding="utf-8")
        (self.tmp / "libc.symbols").write_text(LIBC, encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["facts", "--gate", "semantic-suppressions", "--facts", fdir, "--policy", policy,
                             "--libc", self.tmp / "libc.symbols", "--out", out])
        self.assertExit(outcome, code)
        return sorted((f["rule"], f["target"]) for f in read_json(out)["findings"] if f["rule"] != "unused-allow")

    def test_its_pragma_and_attribute_fail_semantic_suppressions(self):
        own = facts("//rt:require", [unit(pragmas=[(3, 'clang diagnostic ignored "-Wall"')],
                                          attributes=[("no_sanitize", 5)])])
        user = facts("//p:lib", [unit()], deps=["//rt:require"])
        self.assertEqual(self.semantic([own, user, CTEST], 1),
                         [("forbidden-attribute", "//rt:require"), ("pragma", "//rt:require")])

    def test_the_gates_own_target_is_still_not_judged(self):
        own = facts(facts_rt.LABEL, [unit(pragmas=[(3, "once")])])
        user = facts("//p:lib", [unit()], deps=[facts_rt.LABEL])
        self.assertEqual(self.semantic([own, user, CTEST], 0), [])


class TreeAssembly(unittest.TestCase):
    CONFIG = product_layout.ProductConfig("p", [("core/**", product_layout.globs.compile_glob("core/**")),
                                                ("buck-out/**", product_layout.globs.compile_glob("buck-out/**"))], [])

    def test_a_buck_out_segment_anywhere_never_enters_the_tree(self):
        for path in (SPOOF_SOURCE, SPOOF_HEADER, "core/x/buck-out", "buck-out/v2/gen/gate/x.c", "core/BUCK-OUT/x.c"):
            with self.subTest(path=path):
                self.assertTrue(product_layout.is_gate_excluded(path))
        for path in (SPOOF_SOURCE, "buck-out/v2/gen/gate/x.c"):
            self.assertEqual(product_layout.classify(self.CONFIG, path), product_layout.EXCLUDED_BY_GATE)
        for path in ("core/buck-outs/x.c", "core/my-buck-out/x.c", "core/buck-out.c"):
            with self.subTest(path=path):
                self.assertEqual(product_layout.classify(self.CONFIG, path), product_layout.COPY)

    def test_such_a_product_file_is_a_layout_finding(self):
        found = product_layout.coverage_findings(self.CONFIG, [(SPOOF_SOURCE, "100644"), ("core/a.c", "100644")], [])
        self.assertEqual([(rule, path) for rule, path, _ in found], [(product_layout.IGNORED_CODE, SPOOF_SOURCE)])


class GateLibraryLabels(TempDirTestCase):
    """#324 part 1: `ctest` and the vendored libraries are bound to the gate's cell like `rt:require`; a product package
    spelled like them is the product's, in a product grade and with the gate as the root cell."""

    def test_a_product_ctest_label_is_the_products_in_both_cells(self):
        for cell in ("root", "gate"):
            for label in ("//ctest:x", "//ctest:ctest_extra", "//third_party/rogue:rogue", "//third_party/mbedtls:x"):
                with self.subTest(cell=cell, label=label):
                    self.assertEqual(cscan.bind_label(label, cell, "root"), label)
                    self.assertFalse(cscan.is_gate_label(cscan.bind_label(label, cell, "root")))
        # a product grade: the product's own `//ctest:ctest` and `//third_party/mbedtls:mbedtls` keep their spelling
        for label in ("//ctest:ctest", "//ctest:perf", "//third_party/mbedtls:mbedtls"):
            with self.subTest(label=label):
                self.assertEqual(cscan.bind_label(label, "gate", "root"), label)
                self.assertFalse(cscan.is_gate_label(cscan.bind_label(label, "gate", "root")))

    def test_the_gates_own_targets_are_bound_in_their_cell(self):
        for rest in cscan.GATE_LIBRARIES:
            with self.subTest(rest=rest):
                self.assertEqual(cscan.bind_label("//" + rest, "root", "root"), "gate//" + rest)
                self.assertEqual(cscan.bind_label("gate//" + rest, "gate", "root"), "gate//" + rest)
                self.assertTrue(cscan.is_gate_label(cscan.bind_label("//" + rest, "root", "root")))

    def test_it_is_not_exempt_from_missing_dep_facts(self):
        for cell in ("root", "gate"):
            with self.subTest(cell=cell):
                deps = [cscan.bind_label(d, cell, "root") for d in ("//ctest:x", "//third_party/rogue:rogue")]
                if cell == "gate":   # a product package in a product grade
                    deps += [cscan.bind_label(d, cell, "root") for d in ("//ctest:ctest", "//third_party/mbedtls:mbedtls")]
                found = structure.consistency_findings({"//p:a": types.SimpleNamespace(deps=deps)}, {"//p:a": None}, ())
                self.assertEqual(sorted((f["rule"], f["dep"]) for f in found),
                                 sorted(("missing-dep-facts", d) for d in deps))
        bound = [cscan.bind_label(d, "root", "root") for d in ("//ctest:ctest", "//third_party/mbedtls:mbedtls", "//rt:conv")]
        self.assertEqual(structure.consistency_findings({"//p:a": types.SimpleNamespace(deps=bound)}, {"//p:a": None}, ()),
                         [])

    def test_the_lists_name_exactly_the_gates_own_targets(self):
        names = re.findall(r'^\s*name = "([^"]+)"', (REPO / "ctest" / "BUCK").read_text(encoding="utf-8"), re.M)
        allowed = set()
        for listing in ("ALLOWED_LABELS", "ALLOWED_TEST_LABELS"):
            allowed |= facts_third_party.load_allowed_labels(str(REPO / "third_party" / listing))
        self.assertEqual(sorted(cscan.GATE_LIBRARIES),
                         sorted(["ctest:" + n for n in names] + [label[len("gate//"):] for label in allowed]))

    def test_the_fact_scanner_writes_the_deps_bound(self):
        done, doc = Scanners.cscan(self, "//p:a", ["//ctest:ctest", "//ctest:x"], "root")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(doc["deps"], ["//ctest:x", "gate//ctest:ctest"])
        done, doc = Scanners.cscan(self, "//ctest:ctest", ["//ctest:x", "gate//ctest:ctest"], "gate")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual((doc["label"], doc["deps"]), ("//ctest:ctest", ["//ctest:x", "gate//ctest:ctest"]))

    def test_the_third_party_facts_are_bound_alike(self):
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        nm.chmod(0o755)
        found = []
        # #361: rules/third_party.bzl writes the library's label with its cell (`root//...` when the gate is the root cell,
        # its selftests); a label without a cell is never bound, whatever the gate's cell
        for cell, label in (("root", "root//third_party/mbedtls:mbedtls"), ("gate", "gate//third_party/mbedtls:mbedtls"),
                            ("gate", "//third_party/mbedtls:mbedtls"), ("root", "//third_party/mbedtls:mbedtls")):
            out = self.tmp / ("tp-%d.json" % len(found))
            done = subprocess.run([sys.executable, "-I", "-B", TP_FACTS, "--label", label, "--nm", str(nm), "--cscan",
                                   SCANNER, "--gate-cell", cell, "--out", str(out)], capture_output=True, text=True,
                                  timeout=60)
            self.assertEqual(done.returncode, 0, done.stderr)
            found.append(json.loads(out.read_text())["label"])
        self.assertEqual(found, ["gate//third_party/mbedtls:mbedtls", "gate//third_party/mbedtls:mbedtls",
                                 "//third_party/mbedtls:mbedtls", "//third_party/mbedtls:mbedtls"])

    def test_a_root_cell_spelling_is_never_the_trusted_library(self):
        third = facts_third_party.ThirdParty(frozenset(["gate//third_party/mbedtls:mbedtls"]), ())
        fake = types.SimpleNamespace(kind=facts_third_party.KIND)
        products, trusted, found = facts_third_party.split({"//third_party/mbedtls:mbedtls": fake}, third)
        self.assertEqual((products, trusted, [f["rule"] for f in found]), ({}, {}, ["third-party-not-allowed"]))
        products, trusted, found = facts_third_party.split({"gate//third_party/mbedtls:mbedtls": fake}, third)
        self.assertEqual((list(trusted), found), (["gate//third_party/mbedtls:mbedtls"], []))


class MutantsOutputRoot(unittest.TestCase):
    """#324 part 2: `mutants_gate` runs on the grading host, which does not know the action's working directory. It
    places a header with the shared walk (`cscan.OutputRoot.relative_only`), never by splitting at a `buck-out`."""

    PRODUCT = "buck-out/v2/gen/root/%s/core/__core__/buck-headers/core/x.h" % HASH

    def test_a_decoy_buck_out_earlier_in_an_absolute_path(self):
        packages = frozenset(["core"])
        for path in ("/srv/buck-out/v2/gen/gate/work/" + self.PRODUCT, "/srv/buck-out/v2/art/gate/x/core/x.h",
                     "/w/buck-out/v2/gen/toolchains/%s/m/__m__/buck-headers/psa/x.h" % HASH):
            with self.subTest(path=path):
                self.assertFalse(mutants_gate.outside_product(path, packages, "root"))
                self.assertEqual(mutants_gate.product_path(path), path)

    def test_a_relative_path_is_placed_by_the_one_walk(self):
        packages = frozenset(["core"])
        self.assertFalse(mutants_gate.outside_product(self.PRODUCT, packages, "root"))
        self.assertEqual(mutants_gate.product_path(self.PRODUCT), "core/x.h")
        self.assertTrue(mutants_gate.outside_product(REAL_GATE, packages, "root"))
        decoy = "core/buck-out/v2/gen/gate/%s/rt/__require__/buck-headers/rt/require.h" % HASH
        self.assertFalse(mutants_gate.outside_product(decoy, packages, "root"))
        self.assertEqual(mutants_gate.product_path(decoy), decoy)
        self.assertFalse(mutants_gate.outside_product(REAL_GATE.replace("/v2/", "/v9/"), packages, "root"))   # not this root
        self.assertIsNone(cscan.output_tree("/w/" + REAL_GATE, mutants_gate.OUTPUT_ROOT))


    def test_a_product_directory_named_buck_headers(self):
        # #327: a product header under a directory named `buck-headers`, before or after the tree's own segment, is the
        # product's: read after the last segment it would look like a header of no package and not be reported
        packages = frozenset(["m", "n/buck-headers"])
        for path, shown in (("buck-out/v2/gen/root/%s/m/__m__/buck-headers/m/buck-headers/psa/x.h" % HASH,
                             "m/buck-headers/psa/x.h"),
                            ("buck-out/v2/gen/root/%s/n/buck-headers/__n__/buck-headers/n/buck-headers/a.h" % HASH,
                             "n/buck-headers/a.h")):
            with self.subTest(path=path):
                self.assertFalse(mutants_gate.outside_product(path, packages, "root"))
                self.assertEqual(mutants_gate.product_path(path, packages), shown)
        # a segment that only ends in `buck-headers` is no header tree: the path stays reported, as it is
        odd = "buck-out/v2/gen/root/%s/m/__g__/out/xbuck-headers/psa/x.h" % HASH
        self.assertFalse(mutants_gate.outside_product(odd, packages, "root"))
        self.assertEqual(mutants_gate.product_path(odd, packages), odd)
        gate = "buck-out/v2/art/root/third_party/mbedtls/__h__/%s/buck-headers/mbedtls/buck-headers/x.h" % HASH
        self.assertTrue(mutants_gate.outside_product(gate, packages, "root"))


class ForgedLineMarker(TempDirTestCase):
    """#324 part 3: a GNU line marker (`# 1 "<path>" 1`) in a file the compiler read is never one the compiler wrote. The
    structure scanner, which reads the real files, refuses the unit, whatever warning flags the compile had."""

    FORGED = '# 1 "%s" 1\n' % REAL_GATE

    def unit(self, main_text, header_text=None):
        base = self.sub("u%d" % len(os.listdir(self.tmp)))
        (base / "core").mkdir()
        (base / "core" / "a.c").write_text(main_text, encoding="utf-8")
        includes = ""
        if header_text is not None:
            (base / "core" / "a.h").write_text(header_text, encoding="utf-8")
            includes = ". %s\n" % (base / "core" / "a.h")
        files = structure_scan.Files([], (), [GATE_MARKER], output_root=cscan.OutputRoot("v2", str(base)), product_cell="root", product_root=".")
        return structure_scan.unit_facts("//core:core", str(base / "core" / "a.c"), {}, includes, files)

    def test_a_forged_marker_for_a_gate_path_is_refused(self):
        for text in ("int f(void) { return 0; }\n" + self.FORGED + "int g;\n", self.FORGED,
                     '%:/**/1 "x" 1\n', '??= 3 "x"\n', '#\\\n 1 "x" 1\n', '/* a\n */ # 2 "x" 2\n'):
            with self.subTest(text=text):
                with self.assertRaisesRegex(structure_scan.ScanError, "a GNU line marker"):
                    self.unit(text)

    def test_one_in_a_product_header_is_refused_too(self):
        with self.assertRaisesRegex(structure_scan.ScanError, r"core/a\.h:2: a GNU line marker"):
            self.unit('#include "a.h"\n', "int a;\n" + self.FORGED)

    def test_what_is_no_marker_is_not_refused(self):
        texts = ('const char *s = "# 1 \\"x\\" 1";\n', 'int x; /*\n*/ # 1 "x" 1\n', '// a \\\n# 1 "x" 1\n',
                 '#line 1 "x"\n#define N 1\n#include <a/*b.h>\n', "int a = 1 # 2;\n", "char c = '#';\n")
        for text in texts:
            with self.subTest(text=text):
                self.assertEqual(cscan.source_line_markers(text), [])
        self.assertEqual(cscan.source_line_markers('int a;\r\n# 2 "x" 1\r\n#include <a/*b>\n# 3 "y"\n'), [2, 4])

    def test_white_space_and_comments_are_read_as_clang_reads_them(self):
        # #327: each of these is a marker clang 22 honours (checked with `clang -E -std=c17` and the AST's presumed file);
        # the sealed flags make each an error, which is not to be all that stands between a product and a gate path
        marker = self.FORGED
        texts = {"a byte order mark": "\ufeff" + marker, "a NUL": "\x00" + marker, "a NUL after the #": "#\x00 1 \"x\" 1\n",
                 "a no-break space": "\u00a0" + marker, "an ideographic space": "\u3000" + marker,
                 "a universal character name": "\\u00a0" + marker, "a long one": "\\U000000A0" + marker,
                 "a named one": "\\N{NO-BREAK SPACE}" + marker, "a delimited one": "\\u{a0}" + marker,
                 "#pragma GCC dependency": "#pragma GCC dependency <d/*x.h>\n" + marker + "/* */\n",
                 "#pragma clang dependency": "%:pragma clang /**/ dependency <d/*x.h>\n" + marker + "/* */\n",
                 "#embed": "#embed <d/*x.h>\n" + marker + "/* */\n",
                 "__has_embed": "#if __has_embed(<d/*x.h>)\n#endif\n" + marker + "/* */\n",
                 "#warning": "#warning a /* b\n" + marker + "/* */\n", "#error": "# /**/ error/*\n" + marker + "*/\n"}
        for name, text in texts.items():
            with self.subTest(name=name):
                self.assertNotEqual(cscan.source_line_markers(text), [])
        # what clang does not honour stays as it was: a comment opened in a directive that reads no header name or raw
        # text hides the marker, and a byte order mark after the start is no white space
        for text in ("#define H <d/*x.h>\n" + marker + "*/\n", "#pragma dependency <d/*x.h>\n" + marker + "*/\n",
                     "#errors /*\n" + marker + "*/\n", "int a;\n\ufeff" + marker):
            with self.subTest(text=text):
                self.assertEqual(cscan.source_line_markers(text), [])

    def test_in_preprocessed_text_a_forged_marker_reads_like_the_compilers(self):
        # why the refusal reads the real files: the fact scanner's `clang -E` input cannot tell the two apart
        self.assertEqual(traps(REAL_GATE), [True])


class OneRule(unittest.TestCase):
    """#324: the one path walk is `cscan.OutputRoot.tree`, the one label rule `cscan.bind_label` / `cscan.is_gate_label`.
    No module keeps a copy (as `test_the_structure_scanners_gate_headers_use_the_same_walk` pins for `Files.is_gate`)."""

    SPELLING = re.compile(r"""["'](?://ctest:|//third_party/|/buck-out/)|\.split\(\s*["']/?buck-out"""
                          r"""|startswith\(\s*["']//(?:ctest|third_party)""")

    def test_the_old_copies_are_gone(self):
        self.assertFalse(hasattr(structure, "GATE_OWNED"))
        self.assertFalse(hasattr(facts_third_party, "canonical"))
        self.assertFalse(hasattr(facts_third_party, "GATE_PREFIX"))
        for name in ("buck_out_cell", "OUTPUT_KINDS"):
            self.assertFalse(hasattr(mutants_gate, name), name)
        self.assertIsInstance(mutants_gate.OUTPUT_ROOT, cscan.OutputRoot)
        self.assertEqual(mutants_gate.OUTPUT_ROOT.prefixes, [(cscan.OUTPUT_DIR, cscan.DEFAULT_VERSION)])

    def test_no_source_spells_a_gate_label_or_splits_at_buck_out(self):
        hits = []
        for pattern in ("gate/rigor_lib/*.py", "mutate/*.py", "third_party/*.py", "tools/*.py"):
            for path in sorted(REPO.glob(pattern)):
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    if self.SPELLING.search(line):
                        hits.append("%s:%d: %s" % (path.relative_to(REPO), number, line.strip()))
        self.assertEqual(hits, [])


if __name__ == "__main__":
    unittest.main()
