"""`string-function-allowed` (symbols gate): no non-test module's gate-owned allow list names a `str*` or `mb*` function."""

from tests import test_facts
from tests.helpers import TempDirTestCase
from tests.test_facts import CTEST, GLOBAL, facts, unit


class StringFunctionAllowed(TempDirTestCase):
    run_gate = test_facts.FactsCase.run_gate

    def sym(self, kind, policy_body, code, undefined=()):
        target = facts("//p:lib", [unit(defined=["f"], undefined=list(undefined))], kind=kind)
        outcome, result = self.run_gate("symbols", [target, CTEST], policy=GLOBAL + policy_body, expect_code=code)
        return sorted((f["rule"], f["symbol"]) for f in result["findings"] if f["rule"] != "unused-allow")

    def test_a_library_may_not_allow_strlen(self):
        self.assertEqual(self.sym("c_library", '[module."//p:lib"]\nallow = ["strlen"]\n', 1, ["strlen"]),
                         [("string-function-allowed", "strlen")])

    def test_the_entry_is_refused_even_when_nothing_references_it(self):
        self.assertEqual(self.sym("c_library", '[module."//p:lib"]\nallow = ["strcpy", "mbrtowc"]\n', 1),
                         [("string-function-allowed", "mbrtowc"), ("string-function-allowed", "strcpy")])

    def test_a_deny_exempt_entry_is_refused_too(self):
        policy = GLOBAL.replace('deny = [', 'deny = ["strdup", ') + '[module."//p:lib"]\ndeny_exempt = ["strdup"]\n'
        target = facts("//p:lib", [unit(defined=["f"], undefined=["strdup"])])
        _, result = self.run_gate("symbols", [target, CTEST], policy=policy, expect_code=1)
        self.assertEqual([(f["rule"], f["list"]) for f in result["findings"] if f["rule"] == "string-function-allowed"],
                         [("string-function-allowed", "deny_exempt")])

    def test_a_library_calling_strcmp_without_an_entry_is_undeclared(self):
        self.assertEqual(self.sym("c_library", '[module."//p:lib"]\n', 1, ["strcmp"]),
                         [("undeclared-symbol", "strcmp")])

    def test_a_test_module_may_allow_strlen(self):
        self.assertEqual(self.sym("c_test", '[module."//p:lib"]\nallow = ["strlen"]\n', 0, ["strlen"]), [])

    def test_a_fuzzer_may_allow_strlen(self):
        self.assertEqual(self.sym("c_fuzz", '[module."//p:lib"]\nallow = ["strlen"]\n', 0, ["strlen"]), [])

    def test_names_that_only_look_like_string_functions_are_fine(self):
        self.assertEqual(self.sym("c_library", '[module."//p:lib"]\nallow = ["memcpy", "mbox_post", "mbedtls_x"]\n',
                                  0, ["memcpy"]), [])


del test_facts   # borrowed for run_gate only; the loader must not collect the base class again here
