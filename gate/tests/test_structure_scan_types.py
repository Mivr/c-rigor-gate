"""Declared-type facts of the structure scanner (T047), on a reduced real clang AST (data below)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase

SRC = 'typedef int count_t;\nstruct rec { long amount; unsigned char tag; };\nstatic unsigned long h;\nint total(long a, const char *name);\nstatic int hidden(int v);\nint (*pick(void))(int);\nint main(int argc, char **argv) { return argc; }\n'
# `clang -std=c17 -nostdinc -fsyntax-only -Xclang -ast-dump=json` of SRC.c, implicit declarations, bodies, ids and ranges
# dropped, the directory replaced by `@D@`.
AST = '{"kind":"TranslationUnitDecl","loc":{},"inner":[{"kind":"TypedefDecl","loc":{"offset":12,"file":"@D@/SRC.c","line":1,"col":13,"tokLen":7},"name":"count_t","type":{"qualType":"int"},"inner":[{"kind":"BuiltinType","type":{"qualType":"int"}}]},{"kind":"RecordDecl","loc":{"offset":28,"line":2,"col":8,"tokLen":3},"name":"rec","tagUsed":"struct","completeDefinition":true,"inner":[{"kind":"FieldDecl","loc":{"offset":39,"col":19,"tokLen":6},"name":"amount","type":{"qualType":"long"}},{"kind":"FieldDecl","loc":{"offset":61,"col":41,"tokLen":3},"name":"tag","type":{"qualType":"unsigned char"}}]},{"kind":"VarDecl","loc":{"offset":90,"line":3,"col":22,"tokLen":1},"name":"h","mangledName":"h","type":{"qualType":"unsigned long"},"storageClass":"static"},{"kind":"FunctionDecl","loc":{"offset":97,"line":4,"col":5,"tokLen":5},"name":"total","mangledName":"total","type":{"qualType":"int (long, const char *)"},"inner":[{"kind":"ParmVarDecl","loc":{"offset":108,"col":16,"tokLen":1},"name":"a","type":{"qualType":"long"}},{"kind":"ParmVarDecl","loc":{"offset":123,"col":31,"tokLen":4},"name":"name","type":{"qualType":"const char *"}}]},{"kind":"FunctionDecl","loc":{"offset":141,"line":5,"col":12,"tokLen":6},"name":"hidden","mangledName":"hidden","type":{"qualType":"int (int)"},"storageClass":"static","inner":[{"kind":"ParmVarDecl","loc":{"offset":152,"col":23,"tokLen":1},"name":"v","type":{"qualType":"int"}}]},{"kind":"FunctionDecl","loc":{"offset":162,"line":6,"col":7,"tokLen":4},"name":"pick","mangledName":"pick","type":{"qualType":"int (*(void))(int)"},"inner":[]},{"kind":"FunctionDecl","loc":{"offset":184,"line":7,"col":5,"tokLen":4},"name":"main","mangledName":"main","type":{"qualType":"int (int, char **)"},"inner":[{"kind":"ParmVarDecl","loc":{"offset":193,"col":14,"tokLen":4},"isUsed":true,"name":"argc","type":{"qualType":"int"}},{"kind":"ParmVarDecl","loc":{"offset":206,"col":27,"tokLen":4},"name":"argv","type":{"qualType":"char **"}}]}]}'
GATE = "buck-out/v2/gen/gate/0123456789abcdef/rt/__require__/buck-headers/rt/platform.h"
ROOT_GATE = "buck-out/v2/art/root/rt/__require__/0123456789abcdef/buck-headers/rt/platform.h"
SPOOF = "buck-out/v2/art/root/x/root/rt/__require__/0123456789abcdef/buck-headers/rt/platform.h"


class TypeScanTest(TempDirTestCase):
    def types(self, system=False):
        base = str(self.sub("types"))
        with open(os.path.join(base, "SRC.c"), "w", encoding="utf-8") as handle:
            handle.write(SRC)
        ast = json.loads(AST.replace("@D@", base))
        files = structure_scan.Files([base] if system else [], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root=".")
        unit = structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, "", files)
        self.unit = unit
        return {(t["name"], t["where"]): (t["type"], t["line"]) for t in unit["declared_types"]}

    def test_members_objects_typedefs_and_exported_signatures_carry_the_spelled_type(self):
        found = self.types()
        self.assertEqual(found[("amount", "member")], ("long", 2))
        self.assertEqual(found[("tag", "member")], ("unsigned char", 2))
        self.assertEqual(found[("h", "object")], ("unsigned long", 3))
        self.assertEqual(found[("count_t", "typedef")], ("int", 1))
        self.assertEqual(found[("total", "return")], ("int", 4))
        self.assertEqual(found[("total#param1", "param")], ("long", 4))
        self.assertEqual(found[("total#param2", "param")], ("const char *", 4))

    def test_a_static_function_and_a_function_returning_a_function_pointer_have_no_return_fact(self):
        found = self.types()
        self.assertNotIn(("hidden", "return"), found)
        self.assertNotIn(("hidden#param1", "param"), found)
        self.assertNotIn(("pick", "return"), found)

    def test_main_is_recorded_like_any_function(self):
        self.assertEqual(self.types()[("main#param1", "param")], ("int", 7))

    def test_nothing_is_recorded_for_the_toolchains_own_files(self):
        self.assertEqual(self.types(system=True), {})

    def test_gate_headers_are_listed_only_when_read_from_the_gates_tree(self):
        files = structure_scan.Files([], [], ["/root/rt/__require__/"], product_cell="root", product_root=".")
        names = [GATE, ROOT_GATE, SPOOF, "p/rt/platform.h", "rt/platform.h"]
        self.assertEqual(structure_scan.gate_headers(names, files), ["rt/platform.h"])
        self.assertTrue(files.is_gate(GATE) and files.is_gate(ROOT_GATE))
        self.assertFalse(files.is_gate(SPOOF) or files.is_gate("rt/platform.h") or files.is_gate("p/rt/platform.h"))

    def test_the_marker_decides_for_the_root_cell(self):
        self.assertFalse(structure_scan.Files([], [], [], product_cell="root", product_root=".").is_gate(ROOT_GATE))
