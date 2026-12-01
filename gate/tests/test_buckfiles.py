"""Tests for `rigor buckfiles`: red first, every shape of a build file that must be refused."""

import os

from tests.helpers import TempDirTestCase, read_json, run_rigor

LOAD = 'load("@gate//rules:c.bzl", "c_library", "c_test")\n'
GOOD = LOAD + 'c_library(name = "a", srcs = ["a.c"], headers = ["a.h"], deps = [":b", "//x:y"], visibility = ["PUBLIC"])\n'


class BuckFilesCase(TempDirTestCase):
    def check(self, files, code):
        root = self.sub("product")
        for rel, data in files.items():
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data.encode("utf-8") if isinstance(data, str) else data)
        out = self.tmp / "out.json"
        outcome = run_rigor(["buckfiles", "--root", root, "--out", out])
        self.assertExit(outcome, code)
        return sorted(f["rule"] for f in read_json(out)["findings"]) if out.exists() else None

    def red(self, source, *rules, path="BUCK"):
        self.assertEqual(self.check({path: source}, 1), sorted(rules))

    def test_green_build_file(self):
        self.assertEqual(self.check({"core/BUCK": GOOD, "BUCK": GOOD, "core/a.c": "int x;"}, 0), [])

    def test_threads_is_a_boolean_literal_of_c_test_only(self):
        loads = 'load("@gate//rules:c.bzl", "c_library", "c_test")\n'
        for value in ("True", "False"):
            self.assertEqual(self.check({"BUCK": loads + 'c_test(name = "t", srcs = ["t.c"], threads = %s)\n' % value}, 0), [])
        for value in ('"yes"', "1", "None", "flag", "not False", "[True]"):
            with self.subTest(value=value):
                self.setUp()
                self.assertEqual(self.check({"BUCK": loads + 'c_test(name = "t", threads = %s)\n' % value}, 1), ["bad-argument"])
        self.setUp()
        self.assertEqual(self.check({"BUCK": loads + 'c_library(name = "l", threads = True)\n'}, 1), ["bad-argument"])

    def test_green_empty_and_comment_only(self):
        self.assertEqual(self.check({"BUCK": "# nothing here\n"}, 0), [])

    def test_assignment(self):
        self.red(GOOD + 'FLAGS = ["-w"]\n', "bad-statement")

    def test_native_call(self):
        self.red(LOAD + 'native.cxx_library(name = "a", srcs = ["a.c"])\n', "bad-call")

    def test_raw_rule_call(self):
        self.red(LOAD + 'cxx_library(name = "a", srcs = ["a.c"])\n', "bad-call")

    def test_second_load(self):
        self.red(GOOD + 'load("@gate//rules:c.bzl", "c_binary")\n', "extra-load")

    def test_load_of_another_file(self):
        self.red('load("//tools:flags.bzl", "c_library")\n', "bad-load")

    def test_load_of_unknown_symbol(self):
        self.red('load("@gate//rules:c.bzl", "cxx_library")\n', "bad-load")

    def test_load_with_alias(self):
        self.red('load("@gate//rules:c.bzl", lib = "c_library")\n', "bad-load")

    def test_second_load_of_another_file_is_both(self):
        self.red(GOOD + 'load("//x:y.bzl", "z")\n', "bad-load", "extra-load")

    def test_compiler_flags_keyword(self):
        self.red(LOAD + 'c_library(name = "a", srcs = ["a.c"], compiler_flags = ["-w"])\n', "bad-argument")

    def test_kwargs_splat(self):
        self.red(LOAD + 'c_library(**{"name": "a"})\n', "bad-argument")

    def test_positional_argument(self):
        self.red(LOAD + 'c_library("a")\n', "bad-argument")

    def test_glob(self):
        self.red(LOAD + 'c_library(name = "a", srcs = glob(["*.c"]))\n', "bad-argument")

    def test_comprehension_value(self):
        self.red(LOAD + 'c_library(name = "a", srcs = [x for x in ["a.c"]])\n', "bad-argument")

    def lib(self, **kw):
        return LOAD + "c_library(name = \"a\", %s)\n" % ", ".join("%s = %s" % i for i in kw.items())

    def test_glob_forms_are_green(self):
        for value in ('glob(["src/*.c"])', 'glob(["src/*.c", "src/a.c"])', '["a.c"] + glob(["src/*.c"])',
                      'glob(["src/*.c"]) + ["a.c"]', 'glob(["src/scene_*.c"])'):
            with self.subTest(value=value):
                self.setUp()
                self.assertEqual(self.check({"BUCK": self.lib(srcs=value)}, 0), [])
        self.setUp()
        self.assertEqual(self.check({"BUCK": self.lib(srcs='glob(["src/*.c"])', headers='["a.h"] + glob(["src/*.h"])')}, 0), [])
        self.setUp()
        self.assertEqual(self.check({"BUCK": LOAD + 'c_test(name = "t", srcs = glob(["src/t.c"]))\n'}, 0), [])

    def test_glob_forms_that_stay_red(self):
        for value in ('glob(["**/*.c"])', 'glob(["src/**/*.c"])', 'glob(["../src/*.c"])', 'glob(["/src/*.c"])',
                      'glob(["tests/**"])', 'glob(["src/*/*.c"])', 'glob(["src/**.c"])', 'glob(["src/*.cc"])',
                      'glob(["*.c"])', 'glob(["src/a*b*.c"])', 'glob(["src/.c"])', 'glob(["src/..c"])',
                      'glob([])', 'glob(["src/*.c"], exclude = ["src/x.c"])', 'glob(include = ["src/*.c"])',
                      'glob("src/*.c")', 'glob(["src/*.c"], [])', 'glob(PATTERNS)', 'glob(["src/*.c", X])',
                      'glob(["src/*.c"]) + glob(["src/*.h"])', 'glob(["src/*.c"]) + ["a.c"] + ["b.c"]',
                      'glob(["src/*.c"]) + X', 'X + glob(["src/*.c"])', '["a.c"] + ["b.c"]',
                      'glob(["src/*.c"]) + glob(["src/*.c"]) + ["a.c"]', 'glob(["src/*.c"]) * 2', 'glob(["src/*.c"]) + []',
                      'glob(["src/*.c"]) - ["a.c"]', 'native.glob(["src/*.c"])',
                      '[f for f in glob(["src/*.c"])]', 'glob(["src/*.c"]) if X else []'):
            with self.subTest(value=value):
                self.setUp()
                self.red(self.lib(srcs=value), "bad-argument")

    def test_glob_only_in_srcs_and_headers_of_the_three_macros(self):
        for text in (self.lib(deps='glob(["src/*.c"])'), self.lib(name='glob(["src/*.c"])'),
                     self.lib(visibility='glob(["src/*.c"])'), self.lib(system_libs='glob(["src/*.c"])'),
                     LOAD + 'c_test(name = "t", deps = glob(["src/*.c"]))\n',
                     LOADS + 'c_fuzz(name = "f", srcs = glob(["src/*.c"]))\n',
                     LOAD + 'c_library(name = "a", srcs = glob(["tests/**"]))\n'):
            with self.subTest(text=text):
                self.setUp()
                self.red(text, "bad-argument")

    def test_glob_pattern_files_are_not_named_files_of_the_layout(self):
        from rigor_lib import product_layout
        text = self.lib(srcs='glob(["src/*.c"])', headers='["a.h"] + glob(["src/*.h"])')
        self.assertEqual(product_layout.named_files([("BUCK", text)], {"src/a.c", "a.h", "x"}), {"a.h"})

    def test_fuzz_corpus_and_runs(self):
        """T135: `corpus` (string literals) and `runs` (an int literal) on a `c_fuzz`, and nowhere else."""
        head = LOADS + 'c_fuzz(name = "f", srcs = ["f_fuzz.c"], '
        self.assertEqual(self.check({"BUCK": head + 'corpus = ["corpus/a", "corpus/b"], runs = 5000)\n'}, 0), [])
        for tail in ('corpus = glob(["src/*.c"]))', 'corpus = ["a"] + ["b"])', 'corpus = [1])', 'corpus = None)',
                     'corpus = select({"DEFAULT": []}))', 'runs = "5")', 'runs = 5.0)',
                     'runs = True)', 'runs = -5)', 'runs = 2 * 5)', 'runs = [5])', 'runs = N)', 'runs = None)',
                     'corpus = ["a"], seeds = ["a"])'):
            with self.subTest(tail=tail):
                self.setUp()
                self.red(head + tail + "\n", "bad-argument")
        for macro in ("c_library", "c_binary", "c_test"):
            for tail in ('corpus = ["a"]', "runs = 5"):
                with self.subTest(macro=macro, tail=tail):
                    self.setUp()
                    self.red('load("@gate//rules:c.bzl", "%s")\n%s(name = "x", %s)\n' % (macro, macro, tail),
                             "bad-argument")

    def test_concatenation_value(self):
        self.red(LOAD + 'c_library(name = "a", srcs = ["a.c"] + ["b.c"])\n', "bad-argument")

    def test_string_concatenation_value(self):
        self.red(LOAD + 'c_library(name = "a" + "b", srcs = ["a.c"])\n', "bad-argument")

    def test_fstring_value(self):
        self.red(LOAD + 'c_library(name = f"a", srcs = ["a.c"])\n', "bad-argument")

    def test_non_string_values(self):
        self.red(LOAD + 'c_library(name = "a", srcs = [1])\n', "bad-argument")
        self.red(LOAD + 'c_library(name = "a", srcs = None)\n', "bad-argument")
        self.red(LOAD + 'c_library(name = "a", srcs = ("a.c",))\n', "bad-argument")
        self.red(LOAD + 'c_library(name = b"a")\n', "bad-argument")

    def test_select_value(self):
        self.red(LOAD + 'c_library(name = "a", srcs = select({"DEFAULT": ["a.c"]}))\n', "bad-argument")

    def test_deps_must_be_same_cell_labels(self):
        for dep in ("gate//ctest:ctest", "@gate//ctest:ctest", "prelude//cxx:x", "toolchains//:cxx", "root//a:b",
                    "a", "a:b", ":", "//a", "//a:b c", ":a/b", "//a:b:c", ""):
            with self.subTest(dep=dep):
                self.red(LOAD + 'c_library(name = "a", deps = ["%s"])\n' % dep, "bad-argument")
        self.assertEqual(self.check({"BUCK": LOAD + 'c_library(name = "a", deps = [])\n'}, 0), [])

    def test_good_deps(self):
        for dep in (":b", ":b-c_d.e+f", "//pkg:name", "//pkg/sub.dir:n", "//:root"):
            with self.subTest(dep=dep):
                self.setUp()
                self.assertEqual(self.check({"BUCK": LOAD + 'c_library(name = "a", deps = ["%s"])\n' % dep}, 0), [])

    def test_deps_as_a_bare_string_is_not_a_list_of_labels(self):
        self.red(LOAD + 'c_library(name = "a", deps = "//a:b")\n', "bad-argument")

    def test_def_if_for_import_expression_statements(self):
        self.red("def f():\n    pass\n", "bad-statement")
        self.red("if True:\n    pass\n", "bad-statement")
        self.red("for x in []:\n    pass\n", "bad-statement")
        self.red("import os\n", "bad-statement")
        self.red('"just a string"\n', "bad-statement")
        self.red("1 + 1\n", "bad-statement")
        self.red("x: int = 1\n", "bad-statement")

    def test_call_in_a_wrapper(self):
        self.red(LOAD + '(lambda: c_library(name = "a"))()\n', "bad-call")

    def test_parse_errors_are_findings(self):
        self.red("c_library(name = \n", "parse-error")
        self.red("\x00\n", "parse-error")
        self.red(b"\xff\xfe\n", "parse-error")

    def test_system_libs_on_a_library(self):
        self.assertEqual(self.check({"BUCK": LOAD + 'c_library(name = "a", srcs = ["a.c"], system_libs = ["pthread"])\n'}, 0), [])

    def test_system_libs_is_a_c_library_keyword_only(self):
        for macro in ("c_test", "c_binary", "c_fuzz"):
            self.red('load("@gate//rules:c.bzl", "%s")\n%s(name = "a", srcs = ["a.c"], system_libs = ["pthread"])\n'
                     % (macro, macro), "bad-argument")

    def test_system_libs_must_be_literal_strings(self):
        self.red(LOAD + 'c_library(name = "a", srcs = ["a.c"], system_libs = LIBS)\n', "bad-argument")
        self.red(LOAD + 'c_library(name = "a", srcs = ["a.c"], system_libs = [LIB])\n', "bad-argument")

    def test_c_android_so_takes_exports_and_system_libs(self):
        load = 'load("@gate//rules:c.bzl", "c_android_so")\n'
        ok = load + 'c_android_so(name = "a", srcs = ["a.c"], deps = [":b"], exports = ["f"], system_libs = ["android", "log"])\n'
        self.assertEqual(self.check({"BUCK": ok}, 0), [])
        self.red(load + 'c_android_so(name = "a", srcs = ["a.c"], exports = f)\n', "bad-argument")
        self.red(load + 'c_android_so(name = "a", srcs = ["a.c"], exports = ["f"], linker_flags = ["-s"])\n', "bad-argument")
        self.red('load("@gate//rules:c.bzl", "c_library")\nc_library(name = "a", srcs = ["a.c"], exports = ["f"])\n', "bad-argument")

    def test_exported_deps_on_a_library(self):
        self.assertEqual(self.check({"BUCK": LOAD + 'c_library(name = "a", srcs = ["a.c"], exported_deps = [":c", "//p:d"])\n'}, 0), [])

    def test_exported_deps_is_a_c_library_keyword_only(self):
        for macro in ("c_test", "c_binary", "c_fuzz"):
            self.red('load("@gate//rules:c.bzl", "%s")\n%s(name = "a", srcs = ["a.c"], exported_deps = [":c"])\n'
                     % (macro, macro), "bad-argument")

    def test_exported_deps_are_checked_like_deps(self):
        self.red(LOAD + 'c_library(name = "a", exported_deps = ["@prelude//x:y"])\n', "bad-argument")
        self.red(LOAD + 'c_library(name = "a", exported_deps = DEPS)\n', "bad-argument")
        self.red(LOAD + 'c_library(name = "a", exported_deps = glob(["src/*.c"]))\n', "bad-argument")

    def test_exported_deps_may_not_name_a_test(self):
        files = {"BUCK": LOAD + 'c_test(name = "t", srcs = ["t.c"])\n'
                 'c_library(name = "a", srcs = ["a.c"], exported_deps = [":t"])\n'}
        self.assertEqual(self.check(files, 1), ["bad-argument"])

    def test_unknown_keyword(self):
        self.red(LOAD + 'c_library(name = "a", exec_compatible_with = ["x"])\n', "bad-argument")

    def test_bzl_file_anywhere(self):
        self.assertEqual(self.check({"BUCK": GOOD, "deep/er/flags.bzl": "X = 1\n"}, 1), ["forbidden-file"])

    def test_other_build_configuration_files(self):
        for name in ("BUCK.v2", "TARGETS", "TARGETS.v2", "PACKAGE", ".buckconfig", ".buckconfig.local",
                     ".buckroot", "x.bxl", "buck", "Buck", "BUCK.bak", "PACKAGE.v2"):
            with self.subTest(name=name):
                self.assertEqual(self.check({"BUCK": GOOD, "sub/" + name: ""}, 1), ["forbidden-file"])
                self.setUp()

    def test_any_file_under_a_buckconfig_directory(self):
        """#407: Buck2 reads every file of a `.buckconfig.d/` as configuration, whatever the file is called."""
        for path in (".buckconfig.d/x", "sub/.buckconfig.d/notes.txt", ".buckconfig.d/a/b.c", ".buckconfig.local.d/x"):
            with self.subTest(path=path):
                self.assertEqual(self.check({"BUCK": GOOD, path: "[rbe]\n  cache_only = true\n"}, 1),
                                 ["forbidden-file"])
                self.setUp()
        self.assertEqual(self.check({"BUCK": GOOD, "sub/buckconfig.d/x.txt": ""}, 0), [])

    def test_symlinked_build_file_and_directory(self):
        root = self.sub("product")
        (root / "real").mkdir()
        (root / "real" / "BUCK").write_text(GOOD, encoding="utf-8")
        os.symlink("real/BUCK", root / "BUCK")
        os.symlink("real", root / "linkdir")
        out = self.tmp / "out.json"
        self.assertExit(run_rigor(["buckfiles", "--root", root, "--out", out]), 1)
        self.assertEqual(sorted(f["rule"] for f in read_json(out)["findings"]), ["symlink", "symlink"])

    def test_findings_are_deterministic(self):
        first = self.check({"BUCK": GOOD + "X = 1\n", "a/BUCK": GOOD + "Y = 2\n"}, 1)
        out = self.tmp / "out.json"
        before = out.read_bytes()
        run_rigor(["buckfiles", "--root", self.tmp / "product", "--out", out])
        self.assertEqual(out.read_bytes(), before)
        self.assertEqual(first, ["bad-statement", "bad-statement"])

    def test_missing_root_is_exit_2_and_fails_closed(self):
        out = self.tmp / "out.json"
        out.write_text("stale", encoding="utf-8")
        self.assertExit(run_rigor(["buckfiles", "--root", self.tmp / "nope", "--out", out]), 2)
        self.assertEqual(read_json(out)["status"], "FAIL")
        self.assertEqual(read_json(out)["findings"][0]["rule"], "internal-error")


MBED = "gate//third_party/mbedtls:mbedtls"
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


class ThirdPartyLabelCase(TempDirTestCase):
    """Exact labels from the gate-owned allowlist are the only cell-prefixed deps a product may name."""

    def check(self, source, code, allowed=MBED + "\n", extra=()):
        root = self.sub("product")
        (root / "BUCK").write_text(source, encoding="utf-8")
        argv = ["buckfiles", "--root", root, "--out", self.tmp / "out.json"]
        if allowed is not None:
            lst = self.tmp / "ALLOWED_LABELS"
            lst.write_text(allowed, encoding="utf-8")
            argv += ["--allowed-labels", lst]
        outcome = run_rigor(argv + list(extra))
        self.assertExit(outcome, code)
        out = self.tmp / "out.json"
        return sorted((f["rule"], f.get("why")) for f in read_json(out)["findings"])

    def dep(self, label, code, **kw):
        return self.check(LOAD + 'c_library(name = "a", srcs = ["a.c"], deps = ["%s"])\n' % label, code, **kw)

    def test_the_allowlisted_label_is_accepted_by_every_macro(self):
        for macro in ("c_library", "c_binary", "c_test"):
            with self.subTest(macro=macro):
                source = 'load("@gate//rules:c.bzl", "%s")\n%s(name = "a", srcs = ["a.c"], deps = [":b", "%s"])\n' % (
                    macro, macro, MBED)
                self.assertEqual(self.check(source, 0), [])
                self.setUp()

    def test_other_third_party_looking_labels_are_refused(self):
        for label in ("gate//third_party/curl:curl", "gate//third_party/mbedtls:mbedtls_x", "gate//third_party/mbedtls:mbed",
                      "gate//third_party/mbedtls/:mbedtls", "gate//third_party/mbedtls:mbedtls:x",
                      "gate//third_party/mbedtls:*", "gate//third_party/...", "gate//third_party/mbedtls:all",
                      "third_party//mbedtls:mbedtls", "gate//third_party:mbedtls",
                      "gate//third_party/mbedtls:mbedtls_symbols", "gate//third_party/mbedtls:mbedtls_facts"):
            with self.subTest(label=label):
                self.assertEqual(self.dep(label, 1), [("bad-argument", "dep")])
                self.setUp()

    def test_near_misses_of_the_allowlisted_label_are_refused(self):
        for label in (MBED + " ", " " + MBED, "@" + MBED, "@gate//third_party/mbedtls:mbedtls", "GATE//third_party/mbedtls:mbedtls",
                      "gate//third_party/mbedtls:Mbedtls", "gate//third_party//mbedtls:mbedtls",
                      "gate//third_party/./mbedtls:mbedtls", "gate//third_party/mbedtls:mbedtls\n",
                      "root//third_party/mbedtls:mbedtls", "gate//third_party/mbedtls:mbedtls#x"):
            with self.subTest(label=label):
                self.assertEqual(self.dep(label.replace("\n", "\\n"), 1), [("bad-argument", "dep")])
                self.setUp()

    def test_the_label_is_not_allowed_without_the_list_naming_it(self):
        self.assertEqual(self.dep(MBED, 1, allowed="gate//third_party/other:other\n"), [("bad-argument", "dep")])
        self.setUp()
        self.assertEqual(self.dep(MBED, 1, allowed=""), [("bad-argument", "dep")])

    def test_the_label_is_not_a_prefix_match(self):
        self.assertEqual(self.dep(MBED + "x", 1, allowed=MBED + "\n"), [("bad-argument", "dep")])

    def test_the_label_in_any_other_keyword_is_not_a_dep(self):
        # srcs/headers entries are checked by the macros (plain file names), visibility is not a dep.
        found = self.check(LOAD + 'c_library(name = "a", srcs = ["a.c"], visibility = ["%s"])\n' % MBED, 0)
        self.assertEqual(found, [])

    def test_a_bare_string_dep_is_not_a_list(self):
        self.assertEqual(self.check(LOAD + 'c_library(name = "a", deps = "%s")\n' % MBED, 1), [("bad-argument", "dep")])

    def test_list_defects_are_exit_2(self):
        for text in ("# comment\n" + MBED + "\n", MBED + "\n\n", "\n" + MBED + "\n", MBED + "\n" + MBED + "\n",
                     MBED + " \n", "//third_party/mbedtls:mbedtls\n", "gate//third_party/*:x\n",
                     "gate//third_party/mbedtls:mbedtls", MBED + "\r\n", "\xe9\n", "gate//ctest:ctest\n",
                     "gate//x/y:z\n", "prelude//cxx:cxx\n"):
            with self.subTest(text=text):
                self.check(LOAD + 'c_library(name = "a")\n', 2, allowed=text)
                self.setUp()

    def test_a_missing_or_empty_list_file(self):
        self.check(LOAD + 'c_library(name = "a")\n', 2, allowed=None, extra=["--allowed-labels", self.tmp / "nope"])
        self.setUp()
        self.check(LOAD + 'c_library(name = "a")\n', 0, allowed="")

    def test_a_symlinked_list_is_refused(self):
        real = self.tmp / "real"
        real.write_text(MBED + "\n", encoding="utf-8")
        link = self.tmp / "link"
        os.symlink(real, link)
        root = self.sub("product")
        (root / "BUCK").write_text(LOAD + 'c_library(name = "a")\n', encoding="utf-8")
        self.assertExit(run_rigor(["buckfiles", "--root", root, "--allowed-labels", link]), 2)

    def test_the_default_list_is_the_gate_s_own_and_names_mbedtls_and_lvgl_only(self):
        with open(os.path.join(REPO, "third_party", "ALLOWED_LABELS"), encoding="utf-8") as handle:
            self.assertEqual(handle.read(), MBED + "\ngate//third_party/lvgl:lvgl\n")
        found = self.check(LOAD + 'c_library(name = "a", deps = ["%s"])\n' % MBED, 0, allowed=None)
        self.assertEqual(found, [])
        self.setUp()
        self.assertEqual(self.check(LOAD + 'c_library(name = "a", deps = ["gate//third_party/curl:curl"])\n', 1,
                                    allowed=None), [("bad-argument", "dep")])


PEER = "gate//third_party/tls_peer:tls_peer"
LOADS = 'load("@gate//rules:c.bzl", "c_library", "c_binary", "c_test", "c_fuzz")\n'


class TestOnlyLabelCase(TempDirTestCase):
    """The TLS peer label is accepted from a `c_test` and from nothing else, by any route."""

    def check(self, files, code, test_allowed=PEER + "\n"):
        root = self.sub("product")
        for rel, data in files.items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_text(data, encoding="utf-8")
        lst = self.tmp / "ALLOWED_TEST_LABELS"
        lst.write_text(test_allowed, encoding="utf-8")
        allowed = self.tmp / "ALLOWED_LABELS"
        allowed.write_text(MBED + "\n", encoding="utf-8")
        self.assertExit(run_rigor(["buckfiles", "--root", root, "--out", self.tmp / "out.json",
                                   "--allowed-labels", allowed, "--allowed-test-labels", lst]), code)
        return sorted((f["rule"], f.get("why")) for f in read_json(self.tmp / "out.json")["findings"])

    def test_a_test_may_name_it(self):
        self.assertEqual(self.check({"BUCK": LOADS + 'c_test(name = "t", srcs = ["t.c"], deps = [":l", "%s", "%s"])\n' % (PEER, MBED)}, 0), [])

    def test_no_other_macro_may_name_it(self):
        for macro in ("c_library", "c_binary", "c_fuzz"):
            with self.subTest(macro=macro):
                self.setUp()
                found = self.check({"BUCK": LOADS + '%s(name = "a", srcs = ["a.c"], deps = ["%s"])\n' % (macro, PEER)}, 1)
                self.assertEqual(found, [("bad-argument", "test-only-dep")])

    def test_the_list_decides(self):
        self.assertEqual(self.check({"BUCK": LOADS + 'c_test(name = "t", deps = ["%s"])\n' % PEER}, 1, test_allowed=""),
                         [("bad-argument", "dep")])

    def test_other_spellings_are_refused(self):
        for label in ("//third_party/tls_peer:tls_peer", "@" + PEER, "gate//third_party/tls_peer:srv_archive",
                      "gate//third_party/tls_peer:mbedtls_srv", "gate//third_party/tls_peer:tls_peer_symbols",
                      "//third_party/selftest:srv", "//third_party:x", "root//third_party/tls_peer:tls_peer"):
            with self.subTest(label=label):
                self.setUp()
                self.assertEqual(self.check({"BUCK": LOADS + 'c_test(name = "t", deps = ["%s"])\n' % label}, 1),
                                 [("bad-argument", "dep")])

    def test_a_library_may_not_depend_on_a_test_or_on_what_a_test_derives(self):
        for dep in (":t", ":t_facts", ":t_facts_san", ":t_facts_msan", ":t_facts_tsan", ":t_results", ":t_coverage", "//pkg/p:t", "//other/pkg/p:t_results", "//pkg/p:t_facts"):
            with self.subTest(dep=dep):
                self.setUp()
                files = {"p/BUCK": LOADS + 'c_test(name = "t", deps = ["%s"])\n' % PEER,
                         "q/BUCK": LOADS + 'c_library(name = "l", srcs = ["l.c"], deps = [])\n'}
                files["p/BUCK" if dep.startswith(":") else "q/BUCK"] += \
                    'c_binary(name = "b", srcs = ["b.c"], deps = ["%s"])\n' % dep
                self.assertEqual(self.check(files, 1), [("bad-argument", "test-target")])

    def test_nothing_depends_on_a_shared_object_or_on_what_it_derives(self):
        """T-G2: `<name>__lib` is the unchecked link, `<name>__map` its script; only `<name>` is an output."""
        for dep in (":so", ":so_facts", ":so__lib", ":so__map"):
            with self.subTest(dep=dep):
                self.setUp()
                load = 'load("@gate//rules:c.bzl", "c_android_so", "c_library")\n'
                files = {"BUCK": load + 'c_android_so(name = "so", srcs = ["a.c"], exports = ["f"])\n'
                                        'c_library(name = "l", srcs = ["l.c"], deps = ["%s"])\n' % dep}
                self.assertEqual(self.check(files, 1), [("bad-argument", "test-target")])

    def test_c_apk_takes_the_manifest_declaration_and_one_shared_object_of_its_package(self):
        """T-G3: keywords are the declaration only; `so` is a `:name` of a c_android_so of the same BUCK file."""
        load = 'load("@gate//rules:c.bzl", "c_android_so", "c_apk")\n'
        so = 'c_android_so(name = "club", srcs = ["a.c"], exports = ["ANativeActivity_onCreate"])\n'
        apk = ('c_apk(name = "app", so = ":club", package = "org.example.club", label = "Club", version_code = 1, '
               'version_name = "0.1.0", orientation = "landscape", permissions = ["INTERNET"], assets = ["a.txt"])\n')
        self.assertEqual(self.check({"BUCK": load + so + apk}, 0), [])
        self.assertEqual(self.check({"BUCK": load + apk + so}, 0), [])      # declaration order does not matter
        for extra in ('signing = "release"', 'keystore = "k.jks"', 'key = "/k"', 'deps = [":club"]', 'srcs = ["a.c"]',
                      'min_sdk = 28', 'target_sdk = 35', 'has_code = True', 'manifest = "m.xml"', 'compiler_flags = ["-O3"]',
                      'version_code = VERSION', 'permissions = PERMS', 'label = LABEL'):
            with self.subTest(extra=extra):
                self.setUp()
                self.assertEqual({r for r, _ in self.check({"BUCK": load + so + apk[:-2] + ", " + extra + ")\n"}, 1)}, {"bad-argument"})

    def test_c_apk_java_and_resource_declarations_are_literal_data_only(self):
        """T-G3b: java_srcs, res_xml, receivers (literal dicts) and the activity words; never a variable, a call or a raw manifest."""
        load = 'load("@gate//rules:c.bzl", "c_android_so", "c_apk")\n'
        so = 'c_android_so(name = "club", srcs = ["a.c"], exports = ["ANativeActivity_onCreate"])\n'
        head = 'c_apk(name = "app", so = ":club", package = "org.example.club", label = "Club", version_code = 1, version_name = "0.1.0", %s)\n'
        good = ('java_srcs = ["A.java"], java_classes = ["org.example.club.A"], java_packages = ["org.example.club", "org.example.owner"], res_xml = ["d.xml"], application_class = "org.example.club.A", '
                'receivers = [{"name": "org.example.club.A", "permission": "BIND_DEVICE_ADMIN", "exported": True, "actions": ["BOOT_COMPLETED"], '
                '"meta_data": {"android.app.device_admin": "d"}}], launch_mode = "singleTask", lock_task_mode = "if_whitelisted", '
                'exclude_from_recents = True, soft_input_mode = "stateHidden", categories = ["HOME", "DEFAULT"]')
        self.assertEqual(self.check({"BUCK": load + so + head % good}, 0), [])
        for bad in ('java_srcs = JAVA', 'java_srcs = glob(["*.java"])', 'receivers = RECEIVERS', 'receivers = [RECEIVER]',
                    'receivers = [{"name": NAME}]', 'receivers = [{NAME: "x"}]', 'receivers = [{"name": "a", "x": 1}]',
                    'receivers = [{"name": "a", "meta_data": {"k": ["v"]}}]', 'receivers = [{**R}]', 'receivers = {"name": "a"}',
                    'exclude_from_recents = "true"', 'launch_mode = LAUNCH', 'categories = CATS', 'application_class = 5',
                    'java_packages = PKGS', 'java_packages = glob(["*"])', 'java_flags = ["-nowarn"]', 'processors = ["p.P"]', 'raw_manifest = "<receiver/>"', 'manifest_xml = "<a/>"',
                    'javac_flags = []', 'dex_flags = []'):
            with self.subTest(bad=bad):
                self.setUp()
                self.assertEqual({r for r, _ in self.check({"BUCK": load + so + head % bad}, 1)}, {"bad-argument"})

    def test_c_apk_so_must_be_a_local_c_android_so_and_not_a_private_target(self):
        load = 'load("@gate//rules:c.bzl", "c_android_so", "c_apk", "c_library")\n'
        so = 'c_android_so(name = "club", srcs = ["a.c"], exports = ["ANativeActivity_onCreate"])\n'
        head = 'c_apk(name = "app", so = "%s", package = "org.example.club", label = "Club", version_code = 1, version_name = "0.1.0")\n'
        for label in (":club__lib", ":club__map", "//p:club", "@gate//x:y", ":missing", "club", ""):
            with self.subTest(so=label):
                self.setUp()
                self.assertEqual(self.check({"BUCK": load + so + head % label}, 1)[0][0], "bad-argument")
        self.setUp()   # a c_library, or a c_android_so of another package, is not a shared object of this one
        self.assertEqual(self.check({"BUCK": load + 'c_library(name = "club", srcs = ["a.c"])\n' + head % ":club"}, 1),
                         [("bad-argument", "so")])
        self.setUp()
        self.assertEqual(self.check({"BUCK": load + head % ":club", "q/BUCK": load + so}, 1), [("bad-argument", "so")])

    def test_nothing_depends_on_an_apk_or_on_its_check(self):
        load = 'load("@gate//rules:c.bzl", "c_android_so", "c_apk", "c_library")\n'
        for dep in (":app", ":app_check", ":app__lib"):
            with self.subTest(dep=dep):
                self.setUp()
                files = {"BUCK": load + 'c_android_so(name = "club", srcs = ["a.c"], exports = ["ANativeActivity_onCreate"])\n'
                                 'c_apk(name = "app", so = ":club", package = "org.example.club", label = "Club", version_code = 1, version_name = "0.1.0")\n'
                                 'c_library(name = "l", srcs = ["l.c"], deps = ["%s"])\n' % dep}
                self.assertEqual(self.check(files, 1), [("bad-argument", "test-target")])

    def test_similar_names_elsewhere_are_not_refused(self):
        files = {"p/BUCK": LOADS + 'c_test(name = "t")\n',
                 "q/BUCK": LOADS + 'c_library(name = "t", srcs = ["l.c"])\nc_binary(name = "b", deps = [":t", ":t2"])\n'}
        self.assertEqual(self.check(files, 0), [])

    def test_list_defects_are_exit_2(self):
        for text in (PEER, "# x\n" + PEER + "\n", PEER + "\n" + PEER + "\n", "gate//ctest:ctest\n"):
            with self.subTest(text=text):
                self.setUp()
                self.check({"BUCK": LOADS + 'c_test(name = "t")\n'}, 2, test_allowed=text)

    def test_the_default_test_list_is_the_gate_s_own(self):
        with open(os.path.join(REPO, "third_party", "ALLOWED_TEST_LABELS"), encoding="utf-8") as handle:
            self.assertEqual(handle.read(), PEER + "\n")
        root = self.sub("product")
        (root / "BUCK").write_text(LOADS + 'c_test(name = "t", deps = ["%s"])\nc_library(name = "l", deps = ["%s"])\n' % (PEER, PEER),
                                   encoding="utf-8")
        outcome = run_rigor(["buckfiles", "--root", root, "--out", self.tmp / "o.json"])
        self.assertExit(outcome, 1)
        self.assertEqual([(f["rule"], f["why"], f["line"]) for f in read_json(self.tmp / "o.json")["findings"]],
                         [("bad-argument", "test-only-dep", 3)])


CAT_LOAD = 'load("@gate//rules:c.bzl", "c_catalog", "c_library", "c_test")\n'
CAT = ('c_catalog(name = "cat", pots = ["a.pot", "b.pot"], po = {"bg": ["a.bg.po", "b.bg.po"]}, langs = ["bg", "en"],\n'
       '          source_lang = "en", symbol = "lk_cat", runtime = "//lib/fmt/i18n:i18n", visibility = ["PUBLIC"])\n')


class CatalogCase(TempDirTestCase):
    """T105: `c_catalog` takes literal strings, lists of strings and one dict of lists of strings, nothing else."""

    def check(self, source, code, files=None):
        root = self.sub("product")
        (root / "BUCK").write_text(source, encoding="utf-8")
        for rel, data in (files or {}).items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_text(data, encoding="utf-8")
        self.assertExit(run_rigor(["buckfiles", "--root", root, "--out", self.tmp / "out.json"]), code)
        return sorted((f["rule"], f.get("why")) for f in read_json(self.tmp / "out.json")["findings"])

    def bad(self, source, why="value"):
        self.assertEqual(self.check(source, 1), [("bad-argument", why)])

    def test_the_literal_call_is_accepted(self):
        self.assertEqual(self.check(CAT_LOAD + CAT, 0), [])

    def test_more_languages_and_an_empty_dict_are_literal_too(self):
        self.assertEqual(self.check(CAT_LOAD + CAT.replace('{"bg": ["a.bg.po", "b.bg.po"]}', '{"bg": ["a"], "de": []}'), 0), [])
        self.setUp()
        self.assertEqual(self.check(CAT_LOAD + CAT.replace('{"bg": ["a.bg.po", "b.bg.po"]}', "{}"), 0), [])

    def test_a_same_package_runtime_is_accepted(self):
        self.assertEqual(self.check(CAT_LOAD + CAT.replace("//lib/fmt/i18n:i18n", ":i18n"), 0), [])

    def test_deps_are_checked_like_any_dep(self):
        self.assertEqual(self.check(CAT_LOAD + CAT.replace('visibility', 'deps = ["//lib/base/core:core", ":x"], visibility'), 0), [])
        self.setUp()
        self.bad(CAT_LOAD + CAT.replace('visibility', 'deps = ["gate//third_party/curl:curl"], visibility'), "dep")
        self.setUp()
        self.bad(CAT_LOAD + CAT.replace('visibility', 'deps = ":x", visibility'), "dep")

    def test_names_is_a_literal_string_dict(self):
        self.assertEqual(self.check(CAT_LOAD + CAT.replace('visibility', 'names = {"a": "B"}, visibility'), 0), [])
        for value in ('{"a": ["B"]}', '{"a": x}', '{"a": "B" + "C"}', '{k: "B"}', '{**x}', '["a"]', '"a"', 'dict(a = "B")'):
            with self.subTest(value=value):
                self.setUp()
                self.bad(CAT_LOAD + CAT.replace('visibility', 'names = %s, visibility' % value))

    def test_names_belongs_to_the_catalog_only(self):
        self.bad(CAT_LOAD + 'c_library(name = "a", names = {"a": "B"})\n', "keyword")

    def test_the_load_may_name_it(self):
        self.assertEqual(self.check('load("@gate//rules:c.bzl", "c_catalog")\n', 0), [])

    def test_a_computed_po_is_refused(self):
        for po in ('{"bg": glob(["*.po"])}', '{"bg": ["a"] + ["b"]}', '{k: ["a"]}', '{"bg": "a.po"}', '{**x}',
                   '{"bg": [x]}', '{"bg": ["a"], "bg" + "x": []}', 'dict(bg = ["a"])', '["a"]', '"a"'):
            with self.subTest(po=po):
                self.setUp()
                self.bad(CAT_LOAD + CAT.replace('{"bg": ["a.bg.po", "b.bg.po"]}', po))

    def test_a_dict_is_refused_anywhere_else(self):
        for key in ("pots", "langs", "symbol"):
            with self.subTest(key=key):
                self.setUp()
                self.bad(CAT_LOAD + 'c_catalog(name = "cat", %s = {"a": ["b"]})\n' % key)
        self.setUp()
        self.bad(CAT_LOAD + 'c_library(name = "a", srcs = {"a": ["b"]})\n')

    def test_computed_strings_are_refused(self):
        for key, value in (("pots", 'glob(["*.pot"])'), ("pots", '["a"] + ["b"]'), ("langs", "x"), ("symbol", '"a" + "b"'),
                           ("source_lang", "None"), ("symbol", "1"), ("pots", "[1]")):
            with self.subTest(key=key, value=value):
                self.setUp()
                self.bad(CAT_LOAD + 'c_catalog(name = "cat", %s = %s)\n' % (key, value))

    def test_runtime_must_be_one_string(self):
        for value in ('["//a:b"]', "x", '"a" + "b"'):
            with self.subTest(value=value):
                self.setUp()
                self.bad(CAT_LOAD + CAT.replace('"//lib/fmt/i18n:i18n"', value))

    def test_runtime_is_a_dep(self):
        for label in ("gate//third_party/curl:curl", "//a:b:c", "root//a:b", "@x//a:b", ""):
            with self.subTest(label=label):
                self.setUp()
                self.bad(CAT_LOAD + CAT.replace("//lib/fmt/i18n:i18n", label), "dep")

    def test_runtime_may_not_be_a_test(self):
        source = CAT_LOAD + CAT.replace("//lib/fmt/i18n:i18n", ":t") + 'c_test(name = "t", srcs = ["t.c"])\n'
        self.assertEqual(self.check(source, 1), [("bad-argument", "test-target")])

    def test_only_its_own_keywords(self):
        for extra in ('srcs = ["a.c"]', 'headers = ["a.h"]', 'compiler_flags = ["-w"]', "**{}", 'system_libs = ["pthread"]'):
            with self.subTest(extra=extra):
                self.setUp()
                self.bad(CAT_LOAD + 'c_catalog(name = "cat", %s)\n' % extra, "keyword")

    def test_its_keywords_are_not_the_others(self):
        for key in ("pots", "po", "langs", "source_lang", "symbol", "runtime"):
            with self.subTest(key=key):
                self.setUp()
                self.bad(CAT_LOAD + 'c_library(name = "a", %s = ["x"])\n' % key, "keyword")

    def test_positional_is_refused(self):
        self.bad(CAT_LOAD + 'c_catalog("cat")\n', "positional")

    def test_native_and_raw_calls_are_still_refused(self):
        self.assertEqual(self.check(CAT_LOAD + 'native.cxx_library(name = "a")\n', 1), [("bad-call", None)])

    def test_named_catalog_files_are_not_a_finding_here(self):
        self.assertEqual(self.check(CAT_LOAD + CAT, 0, files={"a.pot": "", "a.bg.po": ""}), [])


WASM_LOAD = 'load("@gate//rules:c.bzl", "c_fuzz", "c_library", "c_test", "c_wasm")\n'
# The shape of a product module built for wasm32 (#348: business-apps apps/staffbot/core/abi/BUCK of #342).
WASM_LIB = ('c_library(name = "abi", srcs = ["src/abi.c"], headers = ["abi.h"])\n'
            'c_test(name = "abi_frame_test", srcs = ["tests/abi_frame_test.c"], deps = [":abi"])\n'
            'c_fuzz(name = "abi_fuzz", srcs = ["tests/abi_fuzz.c"], deps = [":abi"], corpus = ["corpus/valid_abi"])\n')
WASM = 'c_wasm(name = "staffbot_wasm", deps = [":abi"], exports = ["sb_abi_version", "sb_call", "__heap_base"])\n'


class WasmCase(TempDirTestCase):
    """#348: `c_wasm` (#341) is a gate macro: `name`, `deps`, `exports`, the int budgets and `visibility`, no sources."""

    def check(self, files, code):
        root = self.sub("product")
        for rel, data in files.items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_text(data, encoding="utf-8")
        self.assertExit(run_rigor(["buckfiles", "--root", root, "--out", self.tmp / "out.json"]), code)
        return sorted((f["rule"], f.get("why")) for f in read_json(self.tmp / "out.json")["findings"])

    def bad(self, call, why, rule="bad-argument"):
        self.assertEqual(self.check({"BUCK": WASM_LOAD + WASM_LIB + call}, 1), [(rule, why)])

    def test_a_library_and_its_wasm_module_pass(self):
        self.assertEqual(self.check({"apps/staffbot/core/abi/BUCK": WASM_LOAD + WASM_LIB + WASM}, 0), [])

    def test_the_load_alone_and_every_keyword_pass(self):
        self.assertEqual(self.check({"BUCK": 'load("@gate//rules:c.bzl", "c_wasm")\n'}, 0), [])
        self.setUp()
        call = ('c_wasm(name = "m", deps = [":abi", "//lib/text:text"], exports = ["f"], stack_bytes = 4096, '
                'memory_pages = 2, visibility = ["PUBLIC"])\n')
        self.assertEqual(self.check({"BUCK": WASM_LOAD + WASM_LIB + call}, 0), [])

    def test_a_wasm_module_has_no_sources_and_no_other_keyword(self):
        for extra in ('srcs = ["a.c"]', 'headers = ["a.h"]', 'srcs = glob(["src/*.c"])', 'system_libs = ["m"]',
                      'exported_deps = [":abi"]', 'compiler_flags = ["-w"]', 'linker_flags = ["-s"]', "**{}",
                      'corpus = ["c"]', 'so = ":abi"'):
            with self.subTest(extra=extra):
                self.setUp()
                self.bad('c_wasm(name = "m", deps = [":abi"], exports = ["f"], %s)\n' % extra, "keyword")

    def test_a_bad_dep_label_is_refused_as_for_the_other_macros(self):
        for label in ("root//a:b", "@x//a:b", "prelude//a:b", "//third_party/x:y", "gate//rt:require", "abi", "//a:b:c", ""):
            with self.subTest(label=label):
                self.setUp()
                self.bad('c_wasm(name = "m", deps = ["%s"], exports = ["f"])\n' % label, "dep")

    def test_deps_that_are_not_a_list_are_refused(self):
        self.bad('c_wasm(name = "m", deps = ":abi", exports = ["f"])\n', "dep")
        for value in ("DEPS", '[":abi"] + DEPS', 'glob(["src/*.c"])', "None", '{"a": ":abi"}'):
            with self.subTest(value=value):
                self.setUp()
                self.bad('c_wasm(name = "m", deps = %s, exports = ["f"])\n' % value, "value")

    def test_exports_are_a_list_of_strings_and_the_budgets_int_literals(self):
        for extra in ('exports = "f"', "exports = EXPORTS", "exports = [1]", 'exports = ["f"] + X', 'stack_bytes = "65536"',
                      "stack_bytes = True", "stack_bytes = 1.5", "stack_bytes = 64 * 1024", "stack_bytes = -16",
                      "memory_pages = None", "memory_pages = [2]", "memory_pages = PAGES"):
            with self.subTest(extra=extra):
                self.setUp()
                call = 'c_wasm(name = "m", deps = [":abi"], %s)\n' % extra
                self.bad(call if extra.startswith("exports") else call.replace(")\n", ', exports = ["f"])\n'), "value")

    def test_positional_is_refused(self):
        self.bad('c_wasm("m", deps = [":abi"], exports = ["f"])\n', "positional")

    def test_its_keywords_are_not_the_other_macros(self):
        for call in ('c_library(name = "l", stack_bytes = 16)\n', 'c_android_so(name = "s", exports = ["f"], memory_pages = 1)\n',
                     'c_binary(name = "b", srcs = ["b.c"], memory_pages = 1)\n'):
            with self.subTest(call=call):
                self.setUp()
                load = 'load("@gate//rules:c.bzl", "c_android_so", "c_binary", "c_library")\n'
                self.assertEqual(self.check({"BUCK": load + call}, 1), [("bad-argument", "keyword")])

    def test_nothing_depends_on_a_wasm_module(self):
        for dep in (":staffbot_wasm", "//apps/abi:staffbot_wasm"):
            with self.subTest(dep=dep):
                self.setUp()
                files = {"apps/abi/BUCK": WASM_LOAD + WASM_LIB + WASM,
                         "apps/app/BUCK": WASM_LOAD + 'c_library(name = "l", srcs = ["l.c"])\n'}
                files["apps/abi/BUCK" if dep.startswith(":") else "apps/app/BUCK"] += \
                    'c_binary(name = "b", srcs = ["b.c"], deps = ["%s"])\n' % dep
                files = {k: v.replace('"c_wasm")', '"c_wasm", "c_binary")') for k, v in files.items()}
                self.assertEqual(self.check(files, 1), [("bad-argument", "test-target")])
        self.setUp()   # nor another wasm module
        self.bad('c_wasm(name = "m", deps = [":staffbot_wasm"], exports = ["f"])\n' + WASM, "test-target")

    def test_an_unknown_macro_is_still_refused(self):
        for call in ('c_wasm32(name = "m", deps = [":abi"], exports = ["f"])\n',
                     'wasm_module(name = "m", deps = [":abi"], exports = ["f"])\n',
                     'native.c_wasm(name = "m", deps = [":abi"], exports = ["f"])\n'):
            with self.subTest(call=call):
                self.setUp()
                self.bad(call, None, rule="bad-call")
        for load in ('load("@gate//rules:c.bzl", "c_wasm32")\n', 'load("@gate//rules:wasm.bzl", "c_wasm")\n',
                     'load("@gate//rules:wasm.bzl", "wasm_module")\n'):
            with self.subTest(load=load):
                self.setUp()
                self.assertEqual(self.check({"BUCK": load}, 1), [("bad-load", None)])
