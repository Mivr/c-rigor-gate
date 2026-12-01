"""Tests for tools/pydeps.py and the closures of rules/rigor_py.bzl (#360): BUCK declares exactly the imports."""

import ast
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from rigor_lib import facts_third_party

ROOT = Path(__file__).resolve().parent.parent.parent
TOOL = ROOT / "tools" / "pydeps.py"
RULE = ROOT / "rules" / "rigor_py.bzl"

spec = importlib.util.spec_from_file_location("pydeps", TOOL)
pydeps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pydeps)

LIST_NAMES = {facts_third_party.ALLOWED_FILE, facts_third_party.TEST_ALLOWED_FILE, facts_third_party.PREFIXES_FILE,
              facts_third_party.LIFETIME_EXPORTS_FILE, facts_third_party.LIFETIME_TYPES_FILE,
              facts_third_party.REGISTRATION_FILE}


def rule_import_program():
    for node in ast.parse(RULE.read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and node.targets[0].id == "_IMPORT":
            return "\n".join(ast.literal_eval(node.value.args[0]))
    raise AssertionError("rules/rigor_py.bzl has no _IMPORT")


def scratch_dir():
    return tempfile.mkdtemp(dir=os.environ.get("TMPDIR", "/var/tmp"))


def copy_file(source_root, target_root, relative):
    destination = Path(target_root) / relative
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(source_root) / relative, destination)


def resource_paths(library):
    labels = {label for target in library.targets.values() for label in target.resources}
    paths = set()
    for label in labels:
        package = label[2:].split(":")[0]
        paths.add("%s/BUCK" % package)
        paths.update(pydeps.resource_files(str(ROOT), label))
    return paths


def copy_library(root):
    library = pydeps.load_library(str(ROOT))
    shutil.copytree(ROOT / pydeps.PACKAGE, Path(root) / pydeps.PACKAGE,
                    ignore=shutil.ignore_patterns("__pycache__"))
    for path in resource_paths(library):
        copy_file(ROOT, root, path)


def main_modules(library, closure):
    target = library.targets[library.closures[closure]]
    return ["%s.%s" % (library.python_package, src[:-3]) for src in target.srcs]


# #358: in a grade, git is read by `clone` alone, through these modules; every other module of the grade reads files.
GIT_READERS = ["approvals_resolve", "gitfacts", "grade_tree"]


def grade_git_importers(library):
    """The targets of the grade's closure (the `grade` driver and all it imports) that import gitrun themselves."""
    return sorted(t.name for t in pydeps.transitive_targets(library, "grade") if "gitrun" in t.deps)


class RealLibraryTests(unittest.TestCase):
    library = pydeps.load_library(str(ROOT))

    def test_only_the_git_readers_of_a_grade_import_gitrun(self):
        self.assertEqual(grade_git_importers(self.library), GIT_READERS)

    def test_buck_declares_exactly_the_imports(self):
        self.assertEqual(pydeps.check(self.library), [])

    def test_the_command_line_check_passes(self):
        done = subprocess.run([sys.executable, "-I", str(TOOL), "--check"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn(" 0 errors", done.stdout)

    def test_an_unknown_package_is_an_error(self):
        done = subprocess.run([sys.executable, "-I", str(TOOL), "--check", "--package", "gate/no_such_package"],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 1)

    def test_only_the_layering_judge_holds_layering_check(self):
        holders = [name for name in sorted(self.library.closures)
                   if "gate/rigor_lib/layering_check.py" in pydeps.closure_files(self.library, name)]
        self.assertEqual(holders, ["judge_layering"])

    def test_the_verdict_closure_holds_no_grade_driver(self):
        """#371: the `rigor_verdict` action is keyed on the verdict's closure, so it holds no judge and no step of the
        grade driver: a change to one of those never re-runs a verdict whose gate results did not change."""
        files = pydeps.closure_files(self.library, "verdict")
        self.assertIn("gate/rigor_lib/verdict.py", files)
        self.assertIn("gate/rigor_lib/verdict_inputs.py", files)
        self.assertNotIn("gate/rigor_lib/layering_check.py", files)
        self.assertEqual([path for path in files if os.path.basename(path).startswith("grade_")], [])

    def test_every_third_party_list_is_a_resource_of_facts_third_party(self):
        lists = {str(path.relative_to(ROOT)) for path in (ROOT / "third_party").rglob("*") if path.name in LIST_NAMES}
        self.assertTrue(lists)
        self.assertLessEqual(lists, set(pydeps.closure_files(self.library, "judge_layering")))

    def test_the_signers_are_resources(self):
        self.assertIn("gate/human_signers", pydeps.closure_files(self.library, "judge_contract"))
        self.assertIn("gate/allowed_signers", pydeps.closure_files(self.library, "judge_suppressions"))

    def test_a_closure_holds_its_package_init(self):
        for name in self.library.closures:
            self.assertIn("gate/rigor_lib/__init__.py", pydeps.closure_files(self.library, name))


class MutationTests(unittest.TestCase):
    def setUp(self):
        self.root = scratch_dir()
        self.addCleanup(shutil.rmtree, self.root)
        copy_library(self.root)

    def path(self, name):
        return Path(self.root) / pydeps.PACKAGE / name

    def append(self, name, text):
        with open(self.path(name), "a", encoding="utf-8") as handle:
            handle.write(text)

    def replace_in_buck(self, old, new):
        text = self.path("BUCK").read_text(encoding="utf-8")
        self.assertEqual(text.count(old), 1, old)
        self.path("BUCK").write_text(text.replace(old, new), encoding="utf-8")

    def errors(self):
        return pydeps.check(pydeps.load_library(self.root))

    def test_the_copy_is_clean(self):
        self.assertEqual(self.errors(), [])

    def test_an_added_undeclared_import_fails(self):
        self.append("layering_os.py", "\nfrom rigor_lib import jsonio\n")
        self.assertEqual(self.errors(),
                         ['layering_os: layering_os.py imports rigor_lib.jsonio, but BUCK does not declare ":jsonio"'])

    def test_an_import_inside_a_function_counts(self):
        self.append("layering_os.py", "\n\ndef later():\n    from rigor_lib.gitrun import git\n    return git\n")
        self.assertEqual(self.errors(),
                         ['layering_os: layering_os.py imports rigor_lib.gitrun, but BUCK does not declare ":gitrun"'])

    def test_a_relative_import_counts(self):
        self.append("layering_os.py", "\nfrom .jsonio import dumps\n")
        self.assertEqual(self.errors(),
                         ['layering_os: layering_os.py imports rigor_lib.jsonio, but BUCK does not declare ":jsonio"'])

    def test_a_relative_import_above_the_package_fails(self):
        self.append("layering_os.py", "\nfrom .. import rigor\n")
        with self.assertRaises(pydeps.BuckError):
            self.errors()

    def test_a_dep_removed_from_buck_fails(self):
        self.replace_in_buck('        ":layering_os",\n', "")
        self.assertEqual(self.errors(), ['layering_check: layering_check.py imports rigor_lib.layering_os, '
                                         'but BUCK does not declare ":layering_os"'])

    def test_a_dep_the_code_does_not_import_fails(self):
        self.replace_in_buck('rigor_py(name = "layering_os", deps = [":findings", ":layering"])',
                             'rigor_py(name = "layering_os", deps = [":findings", ":jsonio", ":layering"])')
        self.assertEqual(self.errors(), ['layering_os: BUCK declares ":jsonio", which layering_os.py does not import'])

    def test_a_module_outside_buck_fails(self):
        self.path("orphan.py").write_text("X = 1\n", encoding="utf-8")
        self.assertEqual(self.errors(), ["orphan.py: must be a src of exactly one rigor_py, is one of []"])

    def test_a_dep_on_an_unknown_target_fails(self):
        self.replace_in_buck('rigor_py(name = "layering_os", deps = [":findings", ":layering"])',
                             'rigor_py(name = "layering_os", deps = [":findings", ":layering", ":nowhere"])')
        self.assertEqual(self.errors(), ["layering_os: dep :nowhere is no rigor_py of the package"])

    def test_importlib_in_a_closure_is_refused(self):
        self.append("layering_os.py", "\nimport importlib\n")
        self.assertEqual(self.errors(),
                         ["judge_layering: layering_os.py imports through importlib or __import__, which a closure refuses"])

    def test_dunder_import_in_a_closure_is_refused(self):
        self.append("layering_os.py", "\nJSON = __import__('json')\n")
        self.assertEqual(self.errors(),
                         ["judge_layering: layering_os.py imports through importlib or __import__, which a closure refuses"])

    def test_a_file_found_from_dunder_file_needs_a_resource(self):
        self.append("layering_os.py", "\nHERE = __file__\n")
        self.assertEqual(self.errors(), ["layering_os: finds files from __file__ but declares no resources"])

    def test_a_missing_resource_file_fails(self):
        os.unlink(Path(self.root) / "third_party" / "lvgl" / "LIFETIME_TYPES")
        self.assertEqual(self.errors(), ["facts_third_party: resource //third_party/lvgl:lists names "
                                         "third_party/lvgl/LIFETIME_TYPES, which does not exist"])

    def test_a_cycle_in_buck_fails(self):
        self.append("layering.py", "\n\ndef later():\n    from rigor_lib import layering_os\n    return layering_os\n")
        self.replace_in_buck('rigor_py(name = "layering", deps = [":errors", ":facts_data", ":jsonio"])',
                             'rigor_py(name = "layering", deps = [":errors", ":facts_data", ":jsonio", ":layering_os"])')
        errors = self.errors()
        self.assertEqual(len(errors), 1, errors)
        self.assertTrue(errors[0].startswith("BUCK deps form a cycle: "), errors)
        self.assertIn("layering -> layering_os -> layering", errors[0])

    def test_a_grade_module_that_imports_gitrun_again_is_seen(self):
        self.append("contract.py", "\nfrom rigor_lib import gitrun\n")
        self.replace_in_buck('        ":gitfacts",\n        ":globs",\n', '        ":gitfacts",\n        ":gitrun",\n        ":globs",\n')
        library = pydeps.load_library(self.root)
        self.assertEqual(pydeps.check(library), [])
        self.assertEqual(grade_git_importers(library), sorted(GIT_READERS + ["contract"]))

    def test_a_statement_that_is_not_a_target_fails(self):
        self.append("BUCK", "\nX = 1\n")
        with self.assertRaises(pydeps.BuckError):
            pydeps.load_library(self.root)


class IsolatedImportTests(unittest.TestCase):
    library = pydeps.load_library(str(ROOT))
    program = rule_import_program()

    def imports(self, closure, dropped=()):
        root = scratch_dir()
        self.addCleanup(shutil.rmtree, root)
        for path in pydeps.closure_files(self.library, closure):
            if path not in dropped:
                copy_file(ROOT, root, path)
        out = os.path.join(root, "imported.txt")
        command = [sys.executable, "-I", "-S", "-B", "-c", self.program, os.path.join(root, "gate"), out]
        done = subprocess.run(command + main_modules(self.library, closure), capture_output=True, text=True, cwd=root)
        return done, out

    def test_every_closure_imports_from_its_own_files(self):
        for closure in sorted(self.library.closures):
            with self.subTest(closure=closure):
                done, out = self.imports(closure)
                self.assertEqual(done.returncode, 0, done.stderr)
                loaded = Path(out).read_text(encoding="utf-8").splitlines()[1:]
                self.assertLessEqual(set(main_modules(self.library, closure)), set(loaded))

    def test_a_closure_missing_a_module_fails_with_import_error(self):
        done, _ = self.imports("judge_layering", dropped={"gate/rigor_lib/layering_os.py"})
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("ImportError: cannot import name 'layering_os' from 'rigor_lib'", done.stderr)


if __name__ == "__main__":
    unittest.main()
