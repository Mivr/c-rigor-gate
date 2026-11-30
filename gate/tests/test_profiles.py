"""Profiles (T127): the technique matrix of P003 4.1, the union rule and the floor rules. No levels (#31)."""

import unittest
from pathlib import Path

from rigor_lib import facts_data, profiles, structure_data
from rigor_lib.profiles import GATE, REPORT

TP_DIR = Path(__file__).resolve().parents[2] / "third_party"
ORDER = ("pure", "parser", "adapter", "concurrent", "wiring", "ui", "safety")
# P003 4.1, one row per technique, one token per profile in ORDER. `-` blank; `G`/`R` gate/report. A cell P003 split
# by rigor level holds its strictest step since #31. Written out independently of profiles.MATRIX.
GRID = {
    "tests_release_san":        "G  G  G  G  G  G  G",
    "msan":                     "G  G  R  R  -  -  G",
    "tsan":                     "-  -  -  G  G  -  -",
    "mutation_zero_survivors":  "G  G  R  R  -  -  G",
    "pseudo_tested_zero":       "G  G  G  G  G  G  G",
    "model_or_property":        "G  G  -  -  -  -  G",
    "fuzz":                     "-  G  G  -  -  -  G",
    "fault_injection_sweep":    "-  -  G  -  -  -  G",
    "real_os_tests":            "-  -  G  G  -  -  -",
    "cproof_no_ub":             "-  G  -  -  -  -  G",
    "cproof_safety_properties": "-  -  -  -  -  -  G",
    "mcdc":                     "-  -  -  -  -  -  G",
    "whole_app_simulation":     "-  -  -  -  G  G  G",
    "oracle_trace_replay":      "-  -  -  -  G  G  -",
    "catalogue_and_layout":     "-  -  -  -  -  G  -",
    "perf_class":               "G  G  G  -  -  -  G",
    "structure_caps":           "R  R  R  R  R  R  G",
}


def expected(token):
    return None if token == "-" else GATE if token == "G" else REPORT


def facts(kind="c_library", undefined=(), defined=(), identifiers=(), data=(), deps=()):
    unit = facts_data.Unit("a.c.o", frozenset(defined), frozenset(), frozenset(undefined), (), (),
                           tuple((n, "a.c", 1) for n in identifiers), (), data=tuple(data))
    return facts_data.Facts("//m:m", kind, tuple(deps), (unit,))


def structure(*functions):
    funcs = tuple(structure_data.Func(name, name, "a.c", 1, 2, 1, False, False, 1, 0, 1, 1, (), (), (), type=ty)
                  for name, ty in functions)
    return structure_data.Structure("//m:m", "c_library", (), ("a.c",),
                                    (structure_data.Unit("a.c", (), funcs, ()),))


class MatrixTest(unittest.TestCase):
    def test_every_cell(self):
        self.assertEqual(set(GRID), set(profiles.TECHNIQUES))
        self.assertEqual(ORDER, profiles.PROFILES)
        for technique, row in GRID.items():
            tokens = row.split()
            self.assertEqual(len(tokens), 7, technique)
            for profile, token in zip(ORDER, tokens):
                got = profiles.required([profile]).get(technique)
                self.assertEqual(got, expected(token), "%s / %s" % (technique, profile))

    def test_union_gate_wins_over_report(self):
        # msan: parser gates, adapter reports -> gate; mutation: adapter reports, parser gates
        both = profiles.required(["adapter", "parser"])
        self.assertEqual(both["msan"], GATE)
        self.assertEqual(both["mutation_zero_survivors"], GATE)
        self.assertEqual(profiles.required(["adapter", "concurrent"])["msan"], REPORT)

    def test_union_adds_techniques(self):
        union = profiles.required(["pure", "parser"])
        for technique in ("fuzz", "cproof_no_ub", "model_or_property", "perf_class"):
            self.assertIn(technique, union)
        self.assertNotIn("tsan", union)
        self.assertEqual(profiles.required(["pure", "parser"]), profiles.required(["parser", "pure"]))

    def test_union_is_each_cell_maximum(self):
        for pair in (("pure", "wiring"), ("adapter", "safety"), ("ui", "concurrent")):
            merged = profiles.required(pair)
            alone = [profiles.required([p]) for p in pair]
            self.assertEqual(set(merged), set(alone[0]) | set(alone[1]))
            for technique, mode in merged.items():
                self.assertEqual(mode == GATE, GATE in (a.get(technique) for a in alone))

    def test_unknown_input_is_refused(self):
        with self.assertRaises(ValueError):
            profiles.required(["fast"])

    def test_no_profile_no_technique(self):
        self.assertEqual(profiles.required([]), {})

    def test_no_cell_names_a_level(self):
        for row in profiles.MATRIX.values():
            self.assertTrue(set(row.values()) <= {"G", "R"}, row)


class FloorTest(unittest.TestCase):
    def floor(self, f, s=None, **kw):
        return profiles.profile_floor(f, s, **kw)

    def test_pure(self):
        self.assertEqual(self.floor(facts(undefined=["memcpy", "strlen"], defined=["f"])), {"pure"})

    def test_f_adapter_syscall(self):
        self.assertEqual(self.floor(facts(undefined=["read"])), {"adapter"})
        self.assertEqual(self.floor(facts(undefined=["clock_gettime", "memcpy"])), {"adapter"})
        reasons = profiles.floor_reasons(facts(undefined=["write", "close"]))
        self.assertEqual(reasons, {"adapter": [("F-adapter", "close"), ("F-adapter", "write")]})

    def test_f_adapter_every_name_of_the_spec(self):
        for name in ("open", "openat", "read", "write", "close", "fsync", "rename", "socket", "connect", "send", "recv",
                     "poll", "getaddrinfo", "clock_gettime"):
            self.assertIn(name, profiles.SYSCALL_IO_SYMBOLS)

    def test_f_adapter_third_party_prefix_and_dep(self):
        self.assertEqual(self.floor(facts(undefined=["mbedtls_ssl_read"]), prefixes=("mbedtls_",)), {"adapter"})
        self.assertEqual(self.floor(facts(undefined=["mbedtls_ssl_read"])), {"pure"})
        dep = facts(deps=["gate//third_party/mbedtls:mbedtls"])
        self.assertEqual(self.floor(dep, third_labels=frozenset(["gate//third_party/mbedtls:mbedtls"])), {"adapter"})
        self.assertEqual(self.floor(dep, third_labels=frozenset(["gate//third_party/x:x"])), {"pure"})
        # #324: a dep spelled `//third_party/...` is a product's (the scanners write the gate's as `gate//...`)
        own = facts(deps=["//third_party/mbedtls:mbedtls"])
        self.assertEqual(self.floor(own, third_labels=frozenset(["gate//third_party/mbedtls:mbedtls"])), {"pure"})

    def test_f_concurrent_symbols(self):
        for name in ("pthread_create", "thrd_create", "mtx_lock", "cnd_wait"):
            self.assertEqual(self.floor(facts(undefined=[name])), {"concurrent"}, name)
        self.assertEqual(self.floor(facts(undefined=["pthreadish", "mtx", "thread_x"])), {"pure"})

    def test_f_concurrent_builtins(self):
        self.assertEqual(self.floor(facts(identifiers=["__atomic_load_n"])), {"concurrent"})
        self.assertEqual(self.floor(facts(identifiers=["__sync_fetch_and_add"])), {"concurrent"})
        self.assertEqual(self.floor(facts(identifiers=["__builtin_trap", "atomic_load"])), {"pure"})

    def test_f_parser_shapes(self):
        for ty in ("int ( unsigned_char * , unsigned_long )", "int ( char * , int )", "long ( void * , unsigned_int )",
                   "void ( int , char * , unsigned_long , int )", "int ( signed_char * , long_long )"):
            self.assertEqual(self.floor(facts(defined=["f"]), structure(("f", ty))), {"parser"}, ty)

    def test_f_parser_non_shapes(self):
        for ty in ("int ( unsigned_long , unsigned_char * )", "int ( int * , unsigned_long )", "int ( char * )",
                   "int ( char * * , unsigned_long )", "int ( char * , double )", "int ( char * , int * )",
                   "int ( void )", "int ( )", "int ( char * , ... )", None):
            self.assertEqual(self.floor(facts(defined=["f"]), structure(("f", ty))), {"pure"}, ty)

    def test_f_parser_exported_only_and_needs_structure(self):
        ty = "int ( unsigned_char * , unsigned_long )"
        self.assertEqual(self.floor(facts(defined=[]), structure(("f", ty))), {"pure"})   # static: not exported
        self.assertEqual(self.floor(facts(defined=["f"])), {"pure"})                      # no structure facts
        reasons = profiles.floor_reasons(facts(defined=["f"]), structure(("f", ty)))
        self.assertEqual(reasons, {"parser": [("F-parser", "f")]})

    def test_f_wiring(self):
        for section in ("data", "bss", "tls"):
            self.assertEqual(self.floor(facts(data=[("g", 4, section, True)])), {"wiring"}, section)
        self.assertEqual(self.floor(facts(data=[("tab", 64, "ro", False)])), {"pure"})
        self.assertEqual(self.floor(facts(kind="c_test", data=[("g", 4, "bss", True)])), {"pure"})

    def test_f_ui_dep_and_prefix(self):
        # #34: linking the gate-owned UI toolkit is a fact; `ui` is no longer declared only.
        dep = facts(deps=["gate//third_party/lvgl:lvgl"])
        self.assertEqual(profiles.floor_reasons(dep)["ui"], [("F-ui", "gate//third_party/lvgl:lvgl")])
        self.assertEqual(self.floor(facts(deps=["//third_party/lvgl:lvgl"])), {"pure"})   # a product's package (#324)
        self.assertEqual(self.floor(facts(undefined=["lv_obj_create"])), {"ui"})
        self.assertEqual(self.floor(facts(undefined=["lvx_init", "LV_ver", "slv_x"], deps=["gate//third_party/mbedtls:mbedtls"])),
                         {"pure"})
        both = profiles.profile_floor(dep, third_labels=frozenset(["gate//third_party/lvgl:lvgl"]))
        self.assertEqual(both, {"adapter", "ui"})

    def test_the_ui_toolkits_are_gate_owned_libraries(self):
        root = TP_DIR
        allowed = set((root / "ALLOWED_LABELS").read_text().split())
        prefixes = set((root / "RESERVED_PREFIXES").read_text().split())
        self.assertTrue(profiles.UI_TOOLKIT_LABELS and profiles.UI_TOOLKIT_LABELS <= allowed)
        self.assertTrue(set(profiles.UI_TOOLKIT_PREFIXES) <= prefixes)

    def test_floors_combine_and_safety_is_never_a_floor(self):
        f = facts(undefined=["read", "pthread_create"], data=[("g", 4, "bss", True)])
        self.assertEqual(self.floor(f), {"adapter", "concurrent", "wiring"})
        for profile in ("safety", "pure"):
            self.assertNotIn(profile, profiles.FLOORED)
        self.assertEqual(set(profiles.FLOORED), set(profiles.RULES))


if __name__ == "__main__":
    unittest.main()
