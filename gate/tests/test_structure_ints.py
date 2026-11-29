"""`plain-integer-type` and `platform-asserts-missing` (T047) in `rigor structure`, on hand-made facts."""

from tests.test_structure import StructureCase, func, module, unit


def typed(text, where="member", name="amount", line=3, file="p/a.c"):
    return {"file": file, "line": line, "name": name, "where": where, "type": text}


def with_types(label, *decls, kind="c_library", src="p/a.c", deps=(), gate=None):
    part = unit(src, [func("f_" + label[-1], file=src)])
    part["declared_types"] = list(decls)
    if gate is not None:
        part["gate_files"] = list(gate)
    return module(label, [part], kind=kind, deps=deps, platform=False)


def policy(*labels):
    return "[global]\n" + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class PlainIntegerTest(StructureCase):
    def rules(self, modules, code, **kw):
        return super().rules(modules, code, policy=policy(*[m["label"] for m in modules]), **kw)

    def check(self, *decls, code=None):
        found = self.rules([with_types("//p:a", *decls)], 1 if code is None else code)
        return found

    def test_every_plain_spelling_is_rejected_in_a_member(self):
        for text in ("int", "long", "short", "unsigned", "unsigned int", "long long", "unsigned long long",
                     "long unsigned int", "signed", "const int", "volatile unsigned short", "short int"):
            self.assertEqual(self.check(typed(text)), ["plain-integer-type"], text)

    def test_arrays_of_plain_integers_are_rejected(self):
        self.assertEqual(self.check(typed("int[4]")), ["plain-integer-type"])
        self.assertEqual(self.check(typed("unsigned long [2][3]")), ["plain-integer-type"])

    def test_fixed_width_size_bool_char_enum_float_and_pointers_pass(self):
        decls = [typed(t, name="m%d" % i) for i, t in enumerate((
            "int64_t", "uint8_t", "size_t", "_Bool", "bool", "char", "unsigned char", "signed char", "float", "double",
            "long double", "enum mode", "struct rec", "union bits", "int *", "const long *", "int (*)(int)",
            "int32_t[4]", "ptrdiff_t", "char *[4]"))]
        self.rules([with_types("//p:a", *decls)], 0)

    def test_each_place_is_checked(self):
        for where in ("member", "object", "param", "return"):
            self.assertEqual(self.check(typed("long", where=where)), ["plain-integer-type"], where)

    def test_a_typedef_of_a_plain_integer_does_not_launder_it(self):
        decls = [typed("int", "typedef", "count_t"), typed("count_t")]
        self.assertEqual(self.check(*decls), ["plain-integer-type"])
        decls = [typed("count_t", "typedef", "total_t"), typed("int", "typedef", "count_t"), typed("total_t")]
        self.assertEqual(self.check(*decls), ["plain-integer-type"])

    def test_a_typedef_of_a_fixed_width_type_and_a_typedef_declaration_itself_pass(self):
        self.rules([with_types("//p:a", typed("int", "typedef", "count_t"), typed("int32_t", "typedef", "id_t"),
                               typed("id_t"), typed("uint64_t", name="other"))], 0)

    def test_an_atomic_plain_integer_is_rejected(self):
        # clang spells `_Atomic int` and `_Atomic(int)` as `_Atomic(int)` (clang-19 -std=c17 -ast-dump=json).
        for text in ("_Atomic(int)", "_Atomic(long)", "_Atomic(unsigned int)", "const _Atomic(short)", "_Atomic(int)[4]"):
            for where in ("member", "object", "param", "return"):
                self.assertEqual(self.check(typed(text, where=where)), ["plain-integer-type"], (text, where))
        self.assertEqual(self.check(typed("int", "typedef", "count_t"), typed("_Atomic(count_t)")), ["plain-integer-type"])

    def test_an_atomic_fixed_width_integer_or_pointer_passes(self):
        self.rules([with_types("//p:a", *[typed(t, name="m%d" % i) for i, t in enumerate((
            "_Atomic(int32_t)", "_Atomic(uint64_t)", "_Atomic(int *)", "_Atomic(_Bool)", "_Atomic(size_t)"))])], 0)

    def test_a_function_declared_through_its_own_typedef_returns_what_the_typedef_wrote(self):
        # `typedef long getter_t(void); getter_t util_count;`: clang spells the declaration, and the definition
        # `long util_count(void) {...}` after it, `getter_t`; the parameters keep their own facts.
        getter = typed("long (void)", "typedef", "getter_t")
        self.assertEqual(self.check(getter, typed("getter_t", "return", "util_count")), ["plain-integer-type"])
        alias = typed("getter_t", "typedef", "getter2_t")
        self.assertEqual(self.check(getter, alias, typed("getter2_t", "return", "util_count")), ["plain-integer-type"])
        self.rules([with_types("//p:a", typed("int64_t (void)", "typedef", "getter_t"),
                               typed("getter_t", "return", "util_count"))], 0)

    def test_a_function_returning_a_function_pointer_typedef_passes(self):
        self.rules([with_types("//p:a", typed("int (*)(int)", "typedef", "fp_t"), typed("fp_t", "return", "pick"),
                               typed("int (*(void))(int)", "typedef", "maker_t"), typed("maker_t", "return", "make"))], 0)

    def test_a_typedef_cycle_terminates(self):
        self.rules([with_types("//p:a", typed("a_t", "typedef", "b_t"), typed("b_t", "typedef", "a_t"), typed("a_t"))], 0)

    def test_main_keeps_the_signature_c_gives_it(self):
        self.rules([with_types("//p:a", typed("int", "return", "main"), typed("int", "param", "main#param1"))], 0)
        self.assertEqual(self.check(typed("int", "return", "mainloop")), ["plain-integer-type"])

    def test_the_finding_names_the_module_place_and_type(self):
        found = self.findings([with_types("//p:a", typed("long", line=9, name="amount"))], 1, policy=policy("//p:a"))
        self.assertEqual([(f["rule"], f["module"], f["file"], f["line"], f["name"], f["where"], f["type"])
                          for f in found],
                         [("plain-integer-type", "//p:a", "p/a.c", 9, "amount", "member", "long")])

    def test_one_declaration_is_one_finding_per_module(self):
        found = self.findings([with_types("//p:a", typed("long", line=9), typed("long", line=9))], 1, policy=policy("//p:a"))
        self.assertEqual(len(found), 1)

    def test_tests_and_fuzz_targets_are_not_graded(self):
        test = with_types("//p:t", typed("long"), kind="c_test", src="p/t.c")
        self.rules([test, with_types("//p:a", typed("int64_t"))], 0)


class PlatformAssertsTest(StructureCase):
    def rules(self, modules, code):
        return super().rules(modules, code, policy=policy(*[m["label"] for m in modules]))

    def test_a_binary_that_never_read_the_platform_header_fails(self):
        self.assertEqual(self.rules([with_types("//p:a", kind="c_binary")], 1), ["platform-asserts-missing"])

    def test_a_binary_that_read_it_passes(self):
        self.rules([with_types("//p:a", kind="c_binary", gate=["rt/platform.h"])], 0)

    def test_another_gate_header_is_not_the_platform_header(self):
        self.assertEqual(self.rules([with_types("//p:a", kind="c_binary", gate=["rt/require.h"])], 1),
                         ["platform-asserts-missing"])

    def test_a_dependency_in_the_closure_may_carry_it_transitively(self):
        lib = with_types("//p:lib", gate=["rt/platform.h"], src="p/lib.c")
        mid = with_types("//p:mid", deps=["//p:lib"], src="p/mid.c")
        top = with_types("//p:a", kind="c_binary", deps=["//p:mid"])
        self.rules([lib, mid, top], 0)

    def test_a_module_outside_the_closure_does_not_count(self):
        lib = with_types("//p:lib", gate=["rt/platform.h"], src="p/lib.c")
        self.assertEqual(self.rules([lib, with_types("//p:a", kind="c_binary")], 1), ["platform-asserts-missing"])

    def test_libraries_and_tests_need_no_platform_header(self):
        self.rules([with_types("//p:a"), with_types("//p:t", kind="c_test", src="p/t.c")], 0)

    def test_each_binary_is_judged_on_its_own_closure(self):
        good = with_types("//p:a", kind="c_binary", gate=["rt/platform.h"])
        bad = with_types("//p:b", kind="c_binary", src="p/b.c")
        found = self.findings([good, bad], 1, policy=policy("//p:a", "//p:b"))
        self.assertEqual([(f["rule"], f["module"]) for f in found], [("platform-asserts-missing", "//p:b")])
