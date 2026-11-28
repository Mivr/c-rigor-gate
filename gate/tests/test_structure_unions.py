"""`union-not-allowed` and `untagged-union` (T041) in `rigor structure`, on hand-made facts."""

from tests.test_structure import StructureCase, func, module, one, unit


def decl(tagged, line=3, file="p/a.c"):
    return {"file": file, "line": line, "tagged": tagged}


def with_unions(label, unions, top=()):
    fn = func("f")
    fn["unions"] = list(unions)
    mod = one(label, [fn])
    if top:
        mod["units"][0]["unions"] = list(top)
    return mod


def policy(*labels, allow=()):
    text = "[global]\n" + ("allow_unions = [%s]\n" % ", ".join('"%s"' % a for a in allow) if allow else "")
    return text + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class UnionTest(StructureCase):
    def test_a_union_in_an_unlisted_module_is_not_allowed_tagged_or_not_in_a_function_or_outside(self):
        for tagged in (True, False):
            for mod in (with_unions("//p:a", [decl(tagged)]), with_unions("//p:a", [], top=[decl(tagged)])):
                self.assertEqual(self.rules([mod], 1, policy=policy("//p:a")), ["union-not-allowed"], tagged)

    def test_a_tagged_union_in_a_listed_module_passes(self):
        mod = with_unions("//p:a", [decl(True)], top=[decl(True, 5)])
        self.assertEqual(self.rules([mod], 0, policy=policy("//p:a", allow=["//p:a"])), [])

    def test_an_untagged_union_in_a_listed_module_is_untagged_union(self):
        for mod in (with_unions("//p:a", [decl(False)]), with_unions("//p:a", [], top=[decl(False)])):
            self.assertEqual(self.rules([mod], 1, policy=policy("//p:a", allow=["//p:a"])), ["untagged-union"])

    def test_the_finding_names_module_and_place(self):
        found = self.findings([with_unions("//p:a", [decl(False, 7)])], 1, policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"]) for f in found], [("//p:a", "p/a.c", 7)])

    def test_the_listing_is_per_module(self):
        other = func("g", file="p/b.c")
        other["unions"] = [decl(True, 9, "p/b.c")]
        mods = [with_unions("//p:a", [decl(True)]), module("//p:b", [unit("p/b.c", [other])])]
        found = self.findings(mods, 1, policy=policy("//p:a", "//p:b", allow=["//p:a"]))
        self.assertEqual([(f["rule"], f["module"]) for f in found], [("union-not-allowed", "//p:b")])

    def test_an_unlisted_allow_unions_module_is_exit_2(self):
        self.run_gate([one("//p:a", [func("f")])], policy=policy("//p:a", allow=["//p:zzz"]), expect=2)

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            fn = func("f")
            fn["unions"] = [decl(False)]
            self.assertEqual(self.rules([module("//p:t", [unit("p/t.c", [fn])], kind=kind)], 0,
                                        policy=policy("//p:t")), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0, policy=policy("//p:a")), [])
        self.assertEqual(self.rules([with_unions("//p:a", [])], 0, policy=policy("//p:a")), [])

    def test_a_bad_flag_or_extra_key_in_the_facts_is_exit_2(self):
        bad = decl(True)
        bad["tagged"] = "yes"
        self.run_gate([with_unions("//p:a", [bad])], policy=policy("//p:a"), expect=2)
        extra = decl(True)
        extra["why"] = "x"
        self.run_gate([with_unions("//p:a", [extra])], policy=policy("//p:a"), expect=2)


class SymbolPolicyAllowUnionsTest(StructureCase):
    def load(self, text):
        from rigor_lib import facts_policy
        path = self.tmp / "sym.toml"
        path.write_text(text, encoding="utf-8")
        return facts_policy.load_policy(str(path))

    def test_a_listed_module_is_accepted(self):
        self.load('[global]\ndeny = []\nallow_unions = ["//p:a"]\n[module."//p:a"]\nallow = []\n')

    def test_an_unlisted_module_is_refused(self):
        from rigor_lib.errors import InternalError
        with self.assertRaises(InternalError):
            self.load('[global]\ndeny = []\nallow_unions = ["//p:zzz"]\n[module."//p:a"]\nallow = []\n')
