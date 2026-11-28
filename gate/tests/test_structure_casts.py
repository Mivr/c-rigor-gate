"""`pointer-cast` (T040) in `rigor structure`, on hand-made facts: red outside the cast module, green inside it."""

from tests.test_structure import StructureCase, func, module, one, unit

KINDS = ("byte-to-object", "unrelated-object", "function-pointer", "pointer-to-integer", "integer-to-pointer",
         "unknown-pointer")


def cast(kind, line=3):
    return {"file": "p/a.c", "line": line, "kind": kind, "from": "uint8_t *", "to": "struct hdr *"}


def with_casts(label, casts, top=()):
    fn = func("f")
    fn["pointer_casts"] = list(casts)
    mod = one(label, [fn])
    if top:
        mod["units"][0]["pointer_casts"] = list(top)
    return mod


def policy(*labels, cast_module=None):
    text = "[global]\n" + ('cast_module = "%s"\n' % cast_module if cast_module else "")
    return text + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class PointerCastTest(StructureCase):
    def test_every_class_is_an_error_in_a_function_and_outside_one(self):
        for kind in KINDS:
            for mod in (with_casts("//p:a", [cast(kind)]), with_casts("//p:a", [], top=[cast(kind)])):
                self.assertEqual(self.rules([mod], 1, policy=policy("//p:a")), ["pointer-cast"], kind)

    def test_the_finding_names_module_place_class_and_types(self):
        found = self.findings([with_casts("//p:a", [cast("byte-to-object", 7)])], 1, policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"], f["cast"], f["source"], f["target"]) for f in found],
                         [("//p:a", "p/a.c", 7, "byte-to-object", "uint8_t *", "struct hdr *")])

    def test_the_cast_module_may_cast_and_another_module_may_not(self):
        other = func("g", file="p/b.c")
        other["pointer_casts"] = [dict(cast("function-pointer", 9), file="p/b.c")]
        mods = [with_casts("//p:a", [cast("byte-to-object")]), module("//p:b", [unit("p/b.c", [other])])]
        found = self.findings(mods, 1, policy=policy("//p:a", "//p:b", cast_module="//p:a"))
        self.assertEqual([f["module"] for f in found], ["//p:b"])

    def test_a_cast_module_that_the_policy_does_not_list_is_exit_2(self):
        self.run_gate([one("//p:a", [func("f")])], policy=policy("//p:a", cast_module="//p:zzz"), expect=2)

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            fn = func("f")
            fn["pointer_casts"] = [cast("byte-to-object")]
            self.assertEqual(self.rules([module("//p:t", [unit("p/t.c", [fn])], kind=kind)], 0,
                                        policy=policy("//p:t")), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0, policy=policy("//p:a")), [])
        self.assertEqual(self.rules([with_casts("//p:a", [])], 0, policy=policy("//p:a")), [])

    def test_a_bad_class_or_extra_key_in_the_facts_is_exit_2(self):
        bad = cast("byte-to-object")
        bad["kind"] = "nonsense"
        self.run_gate([with_casts("//p:a", [bad])], policy=policy("//p:a"), expect=2)
        extra = cast("byte-to-object")
        extra["why"] = "x"
        self.run_gate([with_casts("//p:a", [extra])], policy=policy("//p:a"), expect=2)


class SymbolPolicyCastModuleTest(StructureCase):
    """The symbol policy reader accepts `[global] cast_module` for a listed module and refuses any other."""

    def load(self, text):
        from rigor_lib import facts_policy
        path = self.tmp / "sym.toml"
        path.write_text(text, encoding="utf-8")
        return facts_policy.load_policy(str(path))

    def test_a_listed_module_is_accepted(self):
        self.load('[global]\ndeny = []\ncast_module = "//p:a"\n[module."//p:a"]\nallow = []\n')

    def test_an_unlisted_module_is_refused(self):
        from rigor_lib.errors import InternalError
        with self.assertRaises(InternalError):
            self.load('[global]\ndeny = []\ncast_module = "//p:zzz"\n[module."//p:a"]\nallow = []\n')
