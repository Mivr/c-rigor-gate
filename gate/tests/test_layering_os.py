"""Gate `layering`, rule `os-header-outside-adapter`: OS headers only in the modules a port edge names as provider."""

import unittest

from rigor_lib import cscan, facts_data, layering, layering_os
from tests import test_layering as base
from tests.test_cscan import ROOT, mark, scan


def with_includes(label, headers, deps=(), kind="c_library"):
    unit = facts_data.Unit("a.c.o", frozenset(), frozenset(), frozenset(), (), (), (), (),
                           system_includes=tuple((h, "a.c", 3) for h in headers))
    return facts_data.Facts(label, kind, tuple(sorted(deps)), (unit,))


def rules(facts):
    return [(f["rule"], f["target"], f["header"]) for f in base.judge(facts)[0].findings
            if f["rule"] == layering_os.RULE]


class Classify(unittest.TestCase):
    def test_os_headers(self):
        for name in ("unistd.h", "fcntl.h", "poll.h", "pthread.h", "sys/mman.h", "X11/Xlib.h", "linux/fs.h",
                     "netinet/in.h", "android/log.h"):
            self.assertTrue(layering_os.is_os_header(name), name)

    def test_c_library_headers_are_not(self):
        for name in ("stdio.h", "stdint.h", "string.h", "stdlib.h", "signal.h", "setjmp.h", "time.h", "mbedtls/ssl.h"):
            self.assertFalse(layering_os.is_os_header(name), name)


class Rule(unittest.TestCase):
    def test_core_layer_module_including_unistd_fails(self):
        facts = base.green()
        facts[base.CORE] = with_includes(base.CORE, ["unistd.h", "stdint.h"])
        self.assertEqual(rules(facts), [(layering_os.RULE, base.CORE, "unistd.h")])

    def test_the_port_provider_layer_may_include_os_headers(self):
        facts = base.green()
        facts[base.DS] = with_includes(base.DS, ["fcntl.h", "sys/stat.h"], [base.CORE])
        self.assertEqual(rules(facts), [])

    def test_a_module_that_is_not_the_provider_still_fails_beside_it(self):
        facts = base.green()
        facts[base.DS] = with_includes(base.DS, ["fcntl.h"], [base.CORE])
        facts[base.DOM] = with_includes(base.DOM, ["poll.h"], [base.CORE, base.DS])
        self.assertEqual(rules(facts), [(layering_os.RULE, base.DOM, "poll.h")])

    def test_a_provider_named_by_label(self):
        text = base.GOOD.read_text().replace('to = "lib-ds"\nkind = "port"', 'to = "%s"\nkind = "port"' % base.DS)
        facts = base.green()
        facts[base.DS] = with_includes(base.DS, ["pthread.h"], [base.CORE])
        facts["//lib/ds/other:o"] = with_includes("//lib/ds/other:o", ["pthread.h"], [base.CORE])
        found = [f for f in base.judge(facts, layering.parse(text))[0].findings if f["rule"] == layering_os.RULE]
        self.assertEqual([f["target"] for f in found], ["//lib/ds/other:o"])

    def test_no_port_edge_means_no_adapter(self):
        text = base.GOOD.read_text().replace('kind = "port"\nsymbols = ["ds_init"]', 'kind = "pure"')
        facts = base.green()
        facts[base.DS] = with_includes(base.DS, ["fcntl.h"], [base.CORE])
        found = [f for f in base.judge(facts, layering.parse(text))[0].findings if f["rule"] == layering_os.RULE]
        self.assertEqual([f["target"] for f in found], [base.DS])

    def test_tests_are_exempt(self):
        facts = base.green()
        facts[base.CORE_TEST] = with_includes(base.CORE_TEST, ["unistd.h"], [base.CORE, base.KIT], "c_test")
        self.assertEqual(rules(facts), [])


class Scan(unittest.TestCase):
    def test_a_product_include_of_a_toolchain_header_is_recorded(self):
        text = (mark("a.c") + mark(ROOT + "/unistd.h", 1, " 1 3") + "int close(int);\n" + mark("a.c", 2, " 2")
                + mark(ROOT + "/sys/stat.h", 1, " 1 3") + mark(ROOT + "/sys/types.h", 1, " 1 3 4")
                + mark(ROOT + "/sys/stat.h", 2, " 2 3") + mark("a.c", 3, " 2"))
        self.assertEqual(scan(text)["system_includes"],
                         [{"name": "sys/stat.h", "file": "a.c", "line": 2}, {"name": "unistd.h", "file": "a.c", "line": 1}])

    def test_a_header_the_toolchain_includes_is_not_recorded(self):
        text = (mark("a.c") + mark(ROOT + "/stdio.h", 1, " 1 3") + mark(ROOT + "/sys/types.h", 1, " 1 3 4")
                + mark(ROOT + "/stdio.h", 2, " 2 3") + mark("a.c", 2, " 2"))
        self.assertEqual([i["name"] for i in scan(text)["system_includes"]], ["stdio.h"])

    def test_the_most_specific_root_names_the_header(self):
        inner = ROOT + "/x86_64-linux-gnu"
        text = mark("a.c") + mark(inner + "/sys/mman.h", 1, " 1 3") + mark("a.c", 2, " 2")
        result = scan(text, roots=(ROOT, inner))
        self.assertEqual([i["name"] for i in result["system_includes"]], ["sys/mman.h"])


if __name__ == "__main__":
    unittest.main()
