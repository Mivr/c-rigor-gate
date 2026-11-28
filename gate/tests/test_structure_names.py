"""`reserved-identifier` and `identifier-collision` (T044) in `rigor structure`, on hand-made facts."""

from tests.test_structure import StructureCase, func, module, one, unit


def name(text, kind="function", scope="file", linkage="external", line=3, file="p/a.c", defined=True):
    return {"file": file, "line": line, "name": text, "kind": kind, "scope": scope, "linkage": linkage,
            "defined": defined}


def with_names(label, *decls, kind="c_library", src="p/a.c"):
    part = unit(src, [func("f_" + label[-1], file=src)])
    part["names"] = list(decls)
    return module(label, [part], kind=kind)


def policy(*labels):
    return "[global]\n" + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class ReservedTest(StructureCase):
    def rules(self, modules, code, **kw):
        return super().rules(modules, code, policy=policy(*[m["label"] for m in modules]), **kw)

    def reserved(self, decl):
        return self.rules([with_names("//p:a", decl)], 1)

    def green(self, *decls):
        return self.rules([with_names("//p:a", *decls)], 0)

    def test_a_static_file_scope_name_with_underscore_and_capital_is_reserved(self):
        self.assertEqual(self.reserved(name("_Count", "object", linkage="internal")), ["reserved-identifier"])

    def test_double_underscore_is_reserved_at_every_scope_and_kind(self):
        for kind, scope in (("object", "block"), ("member", "member"), ("tag", "file"), ("type", "file")):
            self.assertEqual(self.reserved(name("__x", kind, scope, "none")),
                             ["reserved-identifier"], (kind, scope))

    def test_underscore_and_lowercase_is_reserved_at_file_scope_and_for_external_names_only(self):
        self.assertEqual(self.reserved(name("_count", "object", linkage="internal")), ["reserved-identifier"])
        self.assertEqual(self.reserved(name("_k", "object", "block", "external")), ["reserved-identifier"])
        self.green(name("_local", "object", "block", "none"), name("_member", "member", "member", "none"))

    def test_the_library_future_directions_are_reserved_for_external_functions_and_objects(self):
        for text in ("strip", "memo", "isolate", "tolerance", "ERANGE2", "E1x"):
            self.assertEqual(self.reserved(name(text)), ["reserved-identifier"], text)
        self.assertEqual(self.reserved(name("tolerance", "object")), ["reserved-identifier"])

    def test_a_prototype_of_a_library_name_is_not_a_definition(self):
        self.green(name("strdup", defined=False), name("tolerance", "object", defined=False))
        self.assertEqual(self.reserved(name("__strdup", defined=False)), ["reserved-identifier"])

    def test_one_name_declared_at_two_places_is_one_finding(self):
        found = self.findings([with_names("//p:a", name("_Count", "object", line=9), name("_Count", "object", line=4))],
                              1, policy=policy("//p:a"))
        self.assertEqual([f["line"] for f in found], [4])

    def test_the_same_names_are_fine_without_external_linkage_or_in_other_kinds(self):
        self.green(name("strip", linkage="internal"), name("tolerance", "type", linkage="none"),
                   name("Err", "enumerator", linkage="none"), name("tolerance", "object", "block", "none"))

    def test_ordinary_names_pass(self):
        self.green(name("count_tags"), name("util_make_ramp"), name("E"), name("Error"), name("st", "object"),
                   name("is_empty"), name("to_text"))

    def test_the_finding_names_module_place_and_name(self):
        found = self.findings([with_names("//p:a", name("_Count", "object", linkage="internal", line=7))], 1,
                              policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"], f["name"]) for f in found],
                         [("//p:a", "p/a.c", 7, "_Count")])

    def test_a_name_from_a_header_is_charged_to_each_module_that_read_it(self):
        both = [with_names("//p:a", name("_Hdr", "type", linkage="none", file="p/h.h")),
                with_names("//p:b", name("_Hdr", "type", linkage="none", file="p/h.h"), src="p/b.c")]
        self.assertEqual(self.rules(both, 1), ["reserved-identifier", "reserved-identifier"])

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            self.assertEqual(self.rules([with_names("//p:t", name("_Count", "object"), kind=kind)], 0), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0), [])
        self.green()

    def test_an_unknown_kind_scope_or_linkage_is_exit_2(self):
        for key, value in (("kind", "sometimes"), ("scope", "sometimes"), ("linkage", "sometimes"), ("defined", "yes")):
            bad = name("x")
            bad[key] = value
            self.run_gate([with_names("//p:a", bad)], policy=policy("//p:a"), expect=2)


class CollisionTest(StructureCase):
    def rules(self, modules, code):
        return super().rules(modules, code, policy=policy(*[m["label"] for m in modules]))

    def test_two_external_functions_that_differ_only_in_case_collide(self):
        found = self.findings([with_names("//p:a", name("util_strip_tag", line=3), name("util_Strip_tag", line=4))], 1,
                              policy=policy("//p:a"))
        self.assertEqual(sorted((f["rule"], f["line"], f["name"], f["clashes"]) for f in found),
                         [("identifier-collision", 3, "util_strip_tag", "util_Strip_tag"),
                          ("identifier-collision", 4, "util_Strip_tag", "util_strip_tag")])

    def test_names_that_differ_only_after_the_31st_character_collide(self):
        stem = "util_a_long_external_name_abcd"      # 30 characters
        self.assertEqual(len(stem), 30)
        self.assertEqual(self.rules([with_names("//p:a", name(stem + "xone"), name(stem + "xtwo"))], 1),
                         ["identifier-collision", "identifier-collision"])
        self.assertEqual(self.rules([with_names("//p:a", name(stem + "one"), name(stem + "two"))], 0), [],
                         "the 31st character differs")

    def test_a_difference_inside_the_first_31_characters_is_fine(self):
        stem = "util_a_long_external_name_abc"       # 29 characters
        self.assertEqual(self.rules([with_names("//p:a", name(stem + "xx_one"), name(stem + "yy_two"))], 0), [])

    def test_the_collision_is_decided_over_all_graded_modules(self):
        other = with_names("//p:b", name("util_Strip_tag"), src="p/b.c")
        self.assertEqual(self.rules([with_names("//p:a", name("util_strip_tag")), other], 1),
                         ["identifier-collision", "identifier-collision"])

    def test_one_name_declared_twice_is_no_collision(self):
        self.assertEqual(self.rules([with_names("//p:a", name("util_sum", line=3, defined=False),
                                                name("util_sum", line=9))], 0), [])

    def test_static_and_member_names_are_not_external_identifiers(self):
        self.assertEqual(self.rules([with_names("//p:a", name("util_x", linkage="internal"),
                                                name("util_X", "member", "member", "none"))], 0), [])

    def test_a_test_target_does_not_collide_with_the_product(self):
        test = with_names("//p:t", name("util_Strip_tag"), kind="c_test", src="p/t.c")
        self.assertEqual(self.rules([with_names("//p:a", name("util_strip_tag")), test], 0), [])
