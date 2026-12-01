"""Declared-name facts of the structure scanner (T044), on a reduced real clang AST (data below)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase

SRC = 'static int _Count;\nint util_strip_tag(int a);\nint count_tags(int __p) { int _local = 0; extern int tolerance; return _local + __p; }\nenum _Kind { _KA, KB };\nstruct tag { int _member; int __m; };\ntypedef int _t;\n'
# `clang -std=c17 -nostdinc -Xclang -ast-dump=json -fsyntax-only` of SRC.c, implicit declarations dropped, types
# removed (the scanner reads none of them for names), the directory replaced by `@D@`.
AST = '{"id":"0x55b3c3d68c98","inner":[{"id":"0x55b3c3dc7e00","kind":"VarDecl","loc":{"col":12,"file":"@D@/SRC.c","line":1,"offset":11,"tokLen":6},"name":"_Count","range":{"begin":{"col":1,"offset":0,"tokLen":6},"end":{"col":12,"offset":11,"tokLen":6}},"storageClass":"static"},{"id":"0x55b3c3dc7f98","inner":[{"id":"0x55b3c3dc7ec8","kind":"ParmVarDecl","loc":{"col":24,"offset":42,"tokLen":1},"name":"a","range":{"begin":{"col":20,"offset":38,"tokLen":3},"end":{"col":24,"offset":42,"tokLen":1}}}],"kind":"FunctionDecl","loc":{"col":5,"line":2,"offset":23,"tokLen":14},"name":"util_strip_tag","range":{"begin":{"col":1,"offset":19,"tokLen":3},"end":{"col":25,"offset":43,"tokLen":1}}},{"id":"0x55b3c3dc80f8","inner":[{"id":"0x55b3c3dc8060","kind":"ParmVarDecl","loc":{"col":20,"offset":65,"tokLen":3},"name":"__p","range":{"begin":{"col":16,"offset":61,"tokLen":3},"end":{"col":20,"offset":65,"tokLen":3}}},{"id":"0x55b3c3dc83a8","inner":[{"id":"0x55b3c3dc8248","inner":[{"id":"0x55b3c3dc81c0","init":"c","inner":[{"id":"0x55b3c3dc8228","kind":"IntegerLiteral","range":{"begin":{"col":40,"offset":85,"tokLen":1},"end":{"col":40,"offset":85,"tokLen":1}},"value":"0"}],"kind":"VarDecl","loc":{"col":31,"offset":76,"tokLen":6},"name":"_local","range":{"begin":{"col":27,"offset":72,"tokLen":3},"end":{"col":40,"offset":85,"tokLen":1}}}],"kind":"DeclStmt","range":{"begin":{"col":27,"offset":72,"tokLen":3},"end":{"col":41,"offset":86,"tokLen":1}}},{"id":"0x55b3c3dc82f0","inner":[{"id":"0x55b3c3dc8278","kind":"VarDecl","loc":{"col":54,"offset":99,"tokLen":9},"name":"tolerance","range":{"begin":{"col":43,"offset":88,"tokLen":6},"end":{"col":54,"offset":99,"tokLen":9}},"storageClass":"extern"}],"kind":"DeclStmt","range":{"begin":{"col":43,"offset":88,"tokLen":6},"end":{"col":63,"offset":108,"tokLen":1}}},{"id":"0x55b3c3dc8398","inner":[{"id":"0x55b3c3dc8378","inner":[{"castKind":"LValueToRValue","id":"0x55b3c3dc8348","inner":[{"id":"0x55b3c3dc8308","kind":"DeclRefExpr","range":{"begin":{"col":72,"offset":117,"tokLen":6},"end":{"col":72,"offset":117,"tokLen":6}}}],"kind":"ImplicitCastExpr","range":{"begin":{"col":72,"offset":117,"tokLen":6},"end":{"col":72,"offset":117,"tokLen":6}}},{"castKind":"LValueToRValue","id":"0x55b3c3dc8360","inner":[{"id":"0x55b3c3dc8328","kind":"DeclRefExpr","range":{"begin":{"col":81,"offset":126,"tokLen":3},"end":{"col":81,"offset":126,"tokLen":3}}}],"kind":"ImplicitCastExpr","range":{"begin":{"col":81,"offset":126,"tokLen":3},"end":{"col":81,"offset":126,"tokLen":3}}}],"kind":"BinaryOperator","opcode":"+","range":{"begin":{"col":72,"offset":117,"tokLen":6},"end":{"col":81,"offset":126,"tokLen":3}}}],"kind":"ReturnStmt","range":{"begin":{"col":65,"offset":110,"tokLen":6},"end":{"col":81,"offset":126,"tokLen":3}}}],"kind":"CompoundStmt","range":{"begin":{"col":25,"offset":70,"tokLen":1},"end":{"col":86,"offset":131,"tokLen":1}}}],"kind":"FunctionDecl","loc":{"col":5,"line":3,"offset":50,"tokLen":10},"name":"count_tags","range":{"begin":{"col":1,"offset":46,"tokLen":3},"end":{"col":86,"offset":131,"tokLen":1}}},{"id":"0x55b3c3dc83d0","inner":[{"id":"0x55b3c3dc8490","kind":"EnumConstantDecl","loc":{"col":14,"offset":146,"tokLen":3},"name":"_KA","range":{"begin":{"col":14,"offset":146,"tokLen":3},"end":{"col":14,"offset":146,"tokLen":3}}},{"id":"0x55b3c3dc84e8","kind":"EnumConstantDecl","loc":{"col":19,"offset":151,"tokLen":2},"name":"KB","range":{"begin":{"col":19,"offset":151,"tokLen":2},"end":{"col":19,"offset":151,"tokLen":2}}}],"kind":"EnumDecl","loc":{"col":6,"line":4,"offset":138,"tokLen":5},"name":"_Kind","range":{"begin":{"col":1,"offset":133,"tokLen":4},"end":{"col":22,"offset":154,"tokLen":1}}},{"completeDefinition":true,"id":"0x55b3c3dc8540","inner":[{"id":"0x55b3c3dc85f8","kind":"FieldDecl","loc":{"col":18,"offset":174,"tokLen":7},"name":"_member","range":{"begin":{"col":14,"offset":170,"tokLen":3},"end":{"col":18,"offset":174,"tokLen":7}}},{"id":"0x55b3c3dc8660","kind":"FieldDecl","loc":{"col":31,"offset":187,"tokLen":3},"name":"__m","range":{"begin":{"col":27,"offset":183,"tokLen":3},"end":{"col":31,"offset":187,"tokLen":3}}}],"kind":"RecordDecl","loc":{"col":8,"line":5,"offset":164,"tokLen":3},"name":"tag","range":{"begin":{"col":1,"offset":157,"tokLen":6},"end":{"col":36,"offset":192,"tokLen":1}},"tagUsed":"struct"},{"id":"0x55b3c3dc86c8","inner":[{"id":"0x55b3c3d68da0","kind":"BuiltinType"}],"kind":"TypedefDecl","loc":{"col":13,"line":6,"offset":207,"tokLen":2},"name":"_t","range":{"begin":{"col":1,"offset":195,"tokLen":7},"end":{"col":13,"offset":207,"tokLen":2}}}],"kind":"TranslationUnitDecl","loc":{},"range":{"begin":{},"end":{}}}'


class NameScanTest(TempDirTestCase):
    def names(self, system=()):
        base = str(self.sub("names"))
        with open(os.path.join(base, "SRC.c"), "w", encoding="utf-8") as handle:
            handle.write(SRC)
        ast = json.loads(AST.replace("@D@", base))
        files = structure_scan.Files([base] if system else [], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root=".")
        unit = structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, "", files)
        self.defined = {n["name"]: n["defined"] for n in unit["names"]}
        return {(n["name"], n["kind"], n["scope"], n["linkage"]): n["line"] for n in unit["names"]}

    def test_file_scope_names_carry_their_kind_scope_and_linkage(self):
        found = self.names()
        self.assertEqual(found[("_Count", "object", "file", "internal")], 1)
        self.assertEqual(found[("util_strip_tag", "function", "file", "external")], 2)
        self.assertEqual(found[("count_tags", "function", "file", "external")], 3)
        self.assertEqual(found[("_t", "type", "file", "none")], 6)

    def test_tags_enumerators_and_members_are_names(self):
        found = self.names()
        self.assertEqual(found[("_Kind", "tag", "file", "none")], 4)
        self.assertEqual(found[("_KA", "enumerator", "file", "none")], 4)
        self.assertEqual(found[("tag", "tag", "file", "none")], 5)
        self.assertEqual(found[("_member", "member", "member", "none")], 5)
        self.assertEqual(found[("__m", "member", "member", "none")], 5)

    def test_parameters_locals_and_a_block_extern_are_block_scope(self):
        found = self.names()
        self.assertEqual(found[("__p", "object", "block", "none")], 3)
        self.assertEqual(found[("_local", "object", "block", "none")], 3)
        self.assertEqual(found[("tolerance", "object", "block", "external")], 3)

    def test_a_prototype_and_a_block_extern_are_not_definitions(self):
        self.names()
        self.assertEqual([self.defined[n] for n in ("util_strip_tag", "count_tags", "tolerance", "_Count")],
                         [False, True, False, True])

    def test_names_in_the_toolchains_own_files_are_not_recorded(self):
        self.assertEqual(self.names(system=True), {})
