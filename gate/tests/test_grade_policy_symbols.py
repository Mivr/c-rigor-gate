"""T055: in `rigor grade` the symbols gate reads the policy whole (B32 follow-up).

Since #31 no level arms or disarms the `exports` check: every listed product module is held to it, a missing list is
an error, and a table that still carries `level` is `policy-level-key`, whatever its value.
"""

import json
import os
from types import SimpleNamespace
from unittest import mock

from rigor_lib import grade_checks
from tests.helpers import TempDirTestCase
from tests.test_facts import CTEST, GLOBAL, LIBC, facts, unit


class GradedSymbolsGate(TempDirTestCase):
    def graded(self, table):
        """The symbols gate's result for a graded run whose policy has `table` for //p:lib."""
        product = self.sub("products/p")
        (product / "product.toml").write_text("name = \"p\"\n", encoding="utf-8")
        (product / "policy.toml").write_text(GLOBAL + '[module."//p:lib"]\n' + table, encoding="utf-8")
        fdir = self.sub("built/facts")
        for name, document in (("a.json", facts("//p:lib", [unit(defined=["f"])])), ("b.json", CTEST)):
            (fdir / name).write_text(json.dumps(document), encoding="utf-8")
        libc = self.tmp / "built" / "libc.symbols"
        libc.write_text(LIBC, encoding="utf-8")
        g = SimpleNamespace(args=SimpleNamespace(product=str(product / "product.toml")),
                            work=str(self.sub("work")), status={"assemble": "PASS"})
        built = grade_checks.FactsBuild(str(fdir), str(libc), {})
        with mock.patch.object(grade_checks, "build_facts", return_value=built):
            return grade_checks.symbols_gate(g)

    def rules(self, result):
        return sorted((f["rule"], f["severity"]) for f in result.findings)

    def test_a_table_without_a_list_fails_the_graded_symbols_gate(self):
        result = self.graded("allow = []\n")
        self.assertEqual(self.rules(result), [("exports-missing", "error")])
        self.assertEqual(result.status, "FAIL")

    def test_an_exports_list_is_compared(self):
        self.assertEqual(self.graded('exports = ["f"]\n').findings, [])
        result = self.graded('exports = ["g"]\n')
        self.assertEqual(self.rules(result), [("unexpected-export", "error")])

    def test_a_level_key_is_an_error_and_lifts_nothing(self):
        for level in ('"L1"', '"L2"', '"L5"', '"l3"', "3", '["L3"]'):
            result = self.graded("level = %s\n" % level)
            self.assertEqual(self.rules(result), [("exports-missing", "error"), ("policy-level-key", "error")], level)
            result = self.graded('level = %s\nexports = ["f"]\n' % level)
            self.assertEqual(self.rules(result), [("policy-level-key", "error")], level)
