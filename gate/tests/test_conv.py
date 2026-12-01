"""T069: `gate//rt:conv` (the checked conversions) is accepted by every gate that looks at dependencies, like
`gate//rt:require`, and by nothing wider; it gets none of `rt:require`'s trap allowance.

The label is matched exactly (#317, round 2 finding 2 of #313): the scanners write `gate//rt:conv` only for the target in
the cell the gate's rule resolved its own targets to (`cscan.bind_label`), so a product package spelled `//rt:conv` in a
product grade is a product module like any other in `structure`'s cast rule and the four fact gates that drop gate code
through `facts_third_party.split` (`semantic-suppressions`, `symbols`, `layering`, `guards`)."""

import json
import os
import re
import subprocess
import sys
import unittest
from types import SimpleNamespace

from rigor_lib import cscan, facts_rt, facts_third_party, guards_gate, layering, layering_check, structure
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_cscan import buck_out
from tests.test_facts import CTEST, POLICY, facts, unit
from tests.test_gate_origin import SCANNER, STRUCTURE
from tests.test_layering import GOOD, THIRD, mod, world
from tests.test_require import Gates, trap_unit
from tests import test_require
from tests import test_gate_origin, test_structure, test_structure_intcasts

CONV = "gate//rt:conv"
SPOOF = "//rt:conv"     # a product package spelled like the gate's label (its own cell, `root`, in a product grade)


class BuckFiles(test_require.TempDirTestCase):
    rules = test_require.BuckFiles.rules

    def test_a_library_a_binary_and_a_test_may_name_it(self):
        for macro in ("c_library", "c_binary", "c_test"):
            with self.subTest(macro=macro):
                self.assertEqual(self.rules('%s(name = "a", srcs = ["a.c"], deps = ["%s", ":b"])\n' % (macro, CONV)),
                                 (0, []))

    def test_a_library_may_export_it_next_to_require(self):
        self.assertEqual(self.rules('c_library(name = "a", srcs = ["a.c"], exported_deps = ["%s", "gate//rt:require"])\n'
                                    % CONV), (0, []))

    def test_nothing_else_of_the_gate_cell_is_accepted(self):
        for label in ("gate//rt:conv2", "gate//rt:convert", "gate//rt:conv_facts", "gate//rt/sub:conv", "gate//rt:Conv",
                      "gate//rt:conv "):
            with self.subTest(label=label):
                self.assertEqual(self.rules('c_library(name = "a", srcs = ["a.c"], deps = ["%s"])\n' % label)[0], 1)

    def test_other_macros_may_not_name_it(self):
        code, rules = self.rules('c_fuzz(name = "f", srcs = ["f.c"], deps = ["%s"])\n' % CONV)
        self.assertEqual((code, rules), (1, ["bad-argument"]))


class Semantic(Gates):
    def test_the_trap_allowance_is_rt_require_alone(self):
        found = self.rules("semantic-suppressions", [facts("//p:lib", [trap_unit()], deps=[CONV]), CTEST], None)
        self.assertEqual(found, [("forbidden-builtin", "__builtin_trap")])

    def test_a_product_package_spelled_like_it_is_judged(self):
        # round 2 finding 2: `//rt:conv` used to be read as `gate//rt:conv` whatever its cell, and its facts were dropped
        policy = POLICY + '[module."%s"]\n' % SPOOF
        own = facts(SPOOF, [unit(pragmas=[(3, 'clang diagnostic ignored "-Wconversion"')],
                                 attributes=[("no_sanitize", 5)])])
        user = facts("//p:lib", [unit()], deps=[SPOOF])
        self.assertEqual(self.rules("semantic-suppressions", [own, user, CTEST], 1, policy),
                         [("forbidden-attribute", "no_sanitize"), ("pragma", SPOOF)])

    def test_the_gates_own_target_is_still_not_judged(self):
        own = facts(CONV, [unit(pragmas=[(3, 'clang diagnostic ignored "-Wconversion"')])])
        user = facts("//p:lib", [unit()], deps=[CONV])
        self.assertEqual(self.rules("semantic-suppressions", [own, user, CTEST], 0), [])


class Symbols(Gates):
    def test_no_facts_and_no_policy_entry_needed(self):
        found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[CONV]), CTEST], 0)
        self.assertEqual(found, [])

    def test_its_facts_may_be_present(self):
        found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[CONV]),
                                         facts(CONV, []), CTEST], 0)
        self.assertEqual(found, [])

    def test_a_product_package_spelled_like_it_is_a_module(self):
        # round 2 finding 2: it needs facts and a policy entry, and its facts are judged
        found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[SPOOF]), CTEST], 1)
        self.assertEqual(found, [("missing-dep-facts", SPOOF)])
        found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[SPOOF]),
                                         facts(SPOOF, [unit(defined=["rt_f"])]), CTEST], 1)
        self.assertEqual(found, [("module-not-in-policy", SPOOF)])


class Layering(unittest.TestCase):
    def run_check(self, label):
        world_ = world(mod("//lib/base/core:core", [label], ["core_add"]), mod(label, [], ["rt_f"]))
        return layering_check.run(world_, layering.load(GOOD), frozenset(), THIRD)

    def test_its_facts_are_outside_the_contract(self):
        result = self.run_check(CONV)
        self.assertEqual([f["rule"] for f in result.findings if f["rule"] != "contract-stale"], [])
        self.assertEqual((result.metadata["modules"], result.metadata["edges"]), (1, 0))

    def test_a_product_package_spelled_like_it_is_a_module(self):
        # round 2 finding 2: it is a module of the product, so the contract must place it, and core's dep is an edge
        result = self.run_check(SPOOF)
        self.assertEqual([(f["rule"], f["target"]) for f in result.findings if f["rule"] != "contract-stale"],
                         [("ungoverned-module", SPOOF)])
        self.assertEqual(result.metadata["edges"], 1)


class Guards(unittest.TestCase):
    """`guards` drops gate code through `facts_third_party.split` too."""

    def decide(self, label):
        own = SimpleNamespace(kind="c_library", units=(SimpleNamespace(guards=(("rt/conv.c", 3, "rt_f"),)),))
        return guards_gate.decide({}, {label: own}, {}, THIRD)

    def test_the_gates_own_target_is_not_a_module(self):
        result = self.decide(CONV)
        self.assertEqual((result.findings, result.metadata["modules"]), ([], 0))

    def test_a_product_package_spelled_like_it_is_judged(self):
        result = self.decide(SPOOF)
        self.assertEqual([(f["rule"], f["module"]) for f in result.findings if f["severity"] == "error"],
                         [("structure-missing", SPOOF)])
        self.assertEqual(result.metadata["modules"], 1)


class Structure(unittest.TestCase):
    def test_no_facts_needed(self):
        deps = {"//p:lib": SimpleNamespace(deps=(CONV,))}
        self.assertEqual(structure.consistency_findings(deps, {"//p:lib": "L3"}, frozenset()), [])

    def test_other_gate_like_labels_still_need_facts(self):
        # `//rt:conv` too (round 2 finding 2): a product package of that name is the product's
        deps = {"//p:lib": SimpleNamespace(deps=("//rt:conv_x", "//rt:convert", SPOOF))}
        found = structure.consistency_findings(deps, {"//p:lib": "L3"}, frozenset())
        self.assertEqual(sorted(f["dep"] for f in found), [SPOOF, "//rt:conv_x", "//rt:convert"])


class StructureCasts(test_structure.StructureCase):
    def test_a_product_package_spelled_like_it_is_graded_by_the_cast_rule(self):
        # round 2 finding 2: its casts are the product's, whatever the package is called
        mod_ = test_structure_intcasts.with_casts(SPOOF, [test_structure_intcasts.cast("narrowing", 4)])
        found = self.findings([mod_], 1, policy=test_structure_intcasts.policy(SPOOF))
        self.assertEqual([(f["rule"], f["module"]) for f in found if f["severity"] == "error"],
                         [("unchecked-narrowing-cast", SPOOF)])


class Labels(unittest.TestCase):
    def test_spellings(self):
        self.assertTrue(all(facts_rt.is_runtime(x) for x in (CONV, facts_rt.LABEL)))
        # #317: no spelling of another cell is the gate's, `//rt:conv` and `//rt:require` included
        self.assertFalse(any(facts_rt.is_runtime(x) for x in (SPOOF, "//rt:require", "root//rt:conv", "//rt:conv2",
                                                              "rt:conv", "x//rt:conv", "", "gate//rt:", "gate//rt:Conv")))
        self.assertFalse(facts_rt.is_require(CONV) or facts_rt.is_require(SPOOF))

    def test_split_drops_it_and_keeps_the_rest(self):
        got = facts_third_party.split({CONV: SimpleNamespace(kind="c_library"),
                                       SPOOF: SimpleNamespace(kind="c_library"),
                                       "//p:lib": SimpleNamespace(kind="c_library")}, THIRD)
        self.assertEqual((sorted(got[0]), got[1], got[2]), (["//p:lib", SPOOF], {}, []))


class Binding(unittest.TestCase):
    """`cscan.bind_label` (#317) binds `gate//rt:conv` exactly as it binds `gate//rt:require`."""

    def test_when_the_gate_is_the_root_cell(self):
        self.assertEqual(cscan.bind_label(SPOOF, "root", "root"), CONV)
        for label in ("//rt:conv2", "//rt:convert", "//x/rt:conv"):
            with self.subTest(label=label):
                self.assertEqual(cscan.bind_label(label, "root", "root"), label)

    def test_when_the_gate_is_not_the_root_cell(self):
        self.assertEqual(cscan.bind_label(CONV, "gate", "root"), CONV)
        for label in (SPOOF, "toolchains//rt:conv", "prelude//rt:conv"):
            with self.subTest(label=label):
                self.assertEqual(cscan.bind_label(label, "gate", "root"), label)
                self.assertFalse(facts_rt.is_runtime(cscan.bind_label(label, "gate", "root")))

    def test_the_scanner_and_the_decisions_name_the_same_targets(self):
        self.assertEqual(sorted(cscan.GATE_SPELLING + "//" + t for t in cscan.GATE_TARGETS), sorted(facts_rt.LABELS))


class ScannerBinding(TempDirTestCase):
    """Both scanners, as the rules run them, write a product's `//rt:conv` dep as it is in a product grade."""

    cscan = test_gate_origin.Scanners.cscan

    def test_the_facts_scanner(self):
        _, doc = self.cscan(SPOOF, [SPOOF, CONV], "gate")
        self.assertEqual((doc["label"], doc["deps"]), (SPOOF, [SPOOF, CONV]))
        _, doc = self.cscan(SPOOF, [SPOOF], "root")
        self.assertEqual((doc["label"], doc["deps"]), (CONV, [CONV]))

    def test_the_structure_scanner(self):
        unit_file = self.tmp / "u.json"
        unit_file.write_text('{"src": "p/a.c"}', encoding="utf-8")
        found = {}
        for cell in ("root", "gate"):
            out = buck_out(self.tmp, "s-%s.json" % cell)   # relative to the working directory, as Buck2 hands it (#402)
            done = subprocess.run([sys.executable, "-I", "-B", STRUCTURE, "combine", "--cscan", SCANNER, "--gate-cell",
                                   cell, "--product-cell", "root", "--product-root", ".", "--label", SPOOF, "--kind", "c_library", "--dep", SPOOF, "--src", "p/a.c",
                                   "--out", out, str(unit_file)], capture_output=True, text=True, timeout=60, cwd=self.tmp)
            self.assertEqual(done.returncode, 0, done.stderr)
            document = json.loads((self.tmp / out).read_text())
            found[cell] = (document["label"], document["deps"])
        self.assertEqual(found, {"root": (CONV, [CONV]), "gate": (SPOOF, [SPOOF])})


class Header(unittest.TestCase):
    """The header itself: every helper is a hand-written static inline function (a function a macro made would be an
    `unmutated-function` of every L3 module that reads it), returns the status and casts at most once."""

    def text(self):
        with open(os.path.join(GATE_DIR.parent, "rt", "conv.h"), encoding="utf-8") as handle:
            return handle.read()

    def test_helpers_are_plain_static_inline_functions(self):
        text = self.text()
        heads = re.findall(r"^static inline enum conv_status (conv_[a-z0-9_]+)\(", text, re.M)
        self.assertGreaterEqual(len(heads), 20)
        self.assertIn("conv_size_to_u16", heads)
        self.assertEqual(len(heads), len(set(heads)))
        self.assertNotIn("#define conv", text)
        self.assertEqual(text.count("return CONV_OK;"), len(heads))
        self.assertEqual(text.count("return CONV_RANGE;"), len(heads))

    def test_a_product_macro_cannot_rename_what_the_helpers_use(self):
        # Round 3 of #313: `#define uint16_t uint8_t` before the header made conv_size_to_u16 check against UINT16_MAX and
        # truncate to 8 bits, with no cast in product text (the helper's casts are the gate's). Every identifier of the
        # helpers' text that is not a keyword, a helper or a macro the toolchain defines (the semantic gate refuses a
        # product `#define` of those) is refused by an `#error` before the first declaration.
        code = re.sub(r"/\*.*?\*/", "", self.text(), flags=re.S)
        guard = re.search(r"^#if (defined\(\w+\)(?: \|\| \\?\s*defined\(\w+\))*)\n#error \"rt/conv\.h: ", code, re.M)
        self.assertIsNotNone(guard)
        guarded = set(re.findall(r"defined\((\w+)\)", guard.group(1)))
        start = code.index("enum conv_status {")
        self.assertLess(guard.start(), start)
        body = "\n".join(line for line in code[start:].splitlines() if not line.startswith("#"))
        used = set(re.findall(r"\b[A-Za-z_]\w*\b", body))
        toolchain = {name for name in used if re.fullmatch(r"U?INT(8|16|32|64)?_(MIN|MAX)|bool", name)}
        helpers = set(re.findall(r"^static inline enum conv_status (conv_[a-z0-9_]+)\(", code, re.M))
        self.assertEqual(used - cscan.KEYWORDS - toolchain - helpers, guarded)
        self.assertIn("uint16_t", guarded)


if __name__ == "__main__":
    unittest.main()
