"""`unchecked-narrowing-cast` (T069) in `rigor structure`, on hand-made facts: red outside the conversion module."""

from tests.test_structure import StructureCase, func, module, one, unit

KINDS = ("narrowing", "float-to-int", "to-enum", "to-bool", "unknown-int")


def cast(kind, line=3):
    return {"file": "p/a.c", "line": line, "kind": kind, "from": "unsigned long", "to": "u16"}


def with_casts(label, casts, top=()):
    fn = func("f")
    fn["int_casts"] = list(casts)
    mod = one(label, [fn])
    if top:
        mod["units"][0]["int_casts"] = list(top)
    return mod


def policy(*labels, conv_module=None):
    text = "[global]\n" + ('conv_module = "%s"\n' % conv_module if conv_module else "")
    return text + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class IntCastTest(StructureCase):
    def test_every_class_is_an_error_in_a_function_and_outside_one(self):
        for kind in KINDS:
            for mod in (with_casts("//p:a", [cast(kind)]), with_casts("//p:a", [], top=[cast(kind)])):
                self.assertEqual(self.rules([mod], 1, policy=policy("//p:a")), ["unchecked-narrowing-cast"], kind)

    def test_the_finding_names_module_place_class_and_types(self):
        found = self.findings([with_casts("//p:a", [cast("narrowing", 7)])], 1, policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"], f["cast"], f["source"], f["target"]) for f in found],
                         [("//p:a", "p/a.c", 7, "narrowing", "unsigned long", "u16")])

    def test_the_conversion_module_may_cast_and_another_module_may_not(self):
        other = func("g", file="p/b.c")
        other["int_casts"] = [dict(cast("narrowing", 9), file="p/b.c")]
        mods = [with_casts("//p:a", [cast("narrowing")]), module("//p:b", [unit("p/b.c", [other])])]
        found = self.findings(mods, 1, policy=policy("//p:a", "//p:b", conv_module="//p:a"))
        self.assertEqual([f["module"] for f in found], ["//p:b"])

    def test_a_conversion_module_that_the_policy_does_not_list_is_exit_2(self):
        self.run_gate([one("//p:a", [func("f")])], policy=policy("//p:a", conv_module="//p:zzz"), expect=2)

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            fn = func("f")
            fn["int_casts"] = [cast("narrowing")]
            self.assertEqual(self.rules([module("//p:t", [unit("p/t.c", [fn])], kind=kind)], 0,
                                        policy=policy("//p:t")), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0, policy=policy("//p:a")), [])
        self.assertEqual(self.rules([with_casts("//p:a", [])], 0, policy=policy("//p:a")), [])

    def test_a_bad_class_or_extra_key_in_the_facts_is_exit_2(self):
        bad = cast("narrowing")
        bad["kind"] = "nonsense"
        self.run_gate([with_casts("//p:a", [bad])], policy=policy("//p:a"), expect=2)
        extra = cast("narrowing")
        extra["why"] = "x"
        self.run_gate([with_casts("//p:a", [extra])], policy=policy("//p:a"), expect=2)


class SymbolPolicyConvModuleTest(StructureCase):
    def load(self, text):
        from rigor_lib import facts_policy
        path = self.tmp / "sym.toml"
        path.write_text(text, encoding="utf-8")
        return facts_policy.load_policy(str(path))

    def test_a_listed_module_is_accepted_and_an_unlisted_one_refused(self):
        from rigor_lib.errors import InternalError
        self.load('[global]\ndeny = []\nconv_module = "//p:a"\n[module."//p:a"]\nallow = []\n')
        with self.assertRaises(InternalError):
            self.load('[global]\ndeny = []\nconv_module = "//p:zzz"\n[module."//p:a"]\nallow = []\n')
