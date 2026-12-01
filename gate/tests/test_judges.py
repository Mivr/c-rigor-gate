"""The judges of `rigor grade` as pure functions (#359, docs/judges.md).

* Golden: every judge, over evidence recorded from real grades of canaries (`fixtures/judges/<case>/`), gives exactly
  the recorded result bytes (and outputs).
* R3: the same judge, run as the Buck2 action of graph step 9 will run it (`python3 -I -S -B` over a directory that holds
  only its `rigor_py_closure`), under a hostile working directory, time zone, hash seed, locale and environment, gives
  the same bytes again.
* The interface: roles, NOT_RUN, internal errors, the driver's metadata, and what a judge may import.

A case is one canary's kept grade (`tools/judge_cases.py` recorded them): the files its judges read, at their paths
under the grade's `--work`, and per gate `manifests/<gate>.json` (paths relative to the case), `expected/<gate>.json`
and, for a judge with outputs, `outputs/<gate>.<name>`.
"""

import ast
import importlib.util
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path
from types import SimpleNamespace

from rigor_lib import grade_judge, jsonio, judge_cmd, judge_io
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests.helpers import GATE_DIR, RIGOR, TempDirTestCase, base_env

ROOT = GATE_DIR.parent
CASES = GATE_DIR / "tests" / "fixtures" / "judges"
spec = importlib.util.spec_from_file_location("pydeps", ROOT / "tools" / "pydeps.py")
pydeps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pydeps)

# How graph step 9 runs a judge: only the closure and the standard library on sys.path.
PROGRAM = "\n".join([
    "import sys",
    "sys.path[:0] = [sys.argv[1]]",
    "module = __import__('rigor_lib.' + sys.argv[2], fromlist=['judge'])",
    "from rigor_lib import judge_io",
    "sys.exit(judge_io.main(module, sys.argv[3:]))",
])
# Modules a judge's closure must never hold: the grade driver, which holds the Grading and runs Buck2.
DRIVER = ("grade.py", "grade_build.py", "grade_checks.py", "grade_context.py", "grade_judge.py", "grade_pipeline.py",
          "grade_sanmodes.py", "grade_steps.py", "grade_structure.py", "grade_applicability.py", "grade_decoupling.py",
          "toolchain_verify.py")
# What a judge module itself may not touch: the clock, randomness, processes, the network, the environment, the
# working directory (judge_io alone takes it as the default root of relative manifest paths, for `rigor judge`).
FORBIDDEN_IMPORTS = {"datetime", "random", "secrets", "socket", "subprocess", "time", "uuid", "urllib", "http"}
FORBIDDEN_CALLS = {"environ", "getenv", "putenv", "getcwd", "chdir", "Grading"}
# The only functions of a judge closure that may start a process or read the working directory or the environment
# (#373 item 2, #395), by module, and why no judgement runs them. Every other function and the module level of every
# module of every judge closure are read; a module named here may import `subprocess` for these functions alone.
EXEMPT = {
    # ssh-keygen verifies the approval signatures in `load_verified`, which only `clone` runs; a judge reads the
    # resolved file (`load_resolved`), which is pure.
    "approvals": {"_ssh_keygen"},
    # `nm` and `readelf` run inside the fact action, and `OutputRoot.of_working_directory` is the root of that action
    # (#403): `OutputRoot` refuses to be built without a base anywhere else.
    "cscan": {"OutputRoot.of_working_directory", "read_relro", "read_data", "read_symbols"},
    # git runs in `clone` and in `rigor approvals resolve`; a judge reads the git facts and the resolved approvals.
    "gitrun": {"git_environment", "_run"},
    "grade_tree": {"clone", "read_blobs"},
    # The working directory is the default `--root` of `rigor judge`, read only for a relative path (#403); `rigor
    # grade` writes absolute paths.
    "judge_io": {"_resolved"},
}


def path_text(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as handle:
        return handle.read()


def _names(node):
    found = set()
    for item in ast.walk(node):
        if isinstance(item, ast.Import):
            found |= {alias.name.split(".")[0] for alias in item.names} & FORBIDDEN_IMPORTS
        elif isinstance(item, ast.ImportFrom) and item.module and item.module.split(".")[0] in FORBIDDEN_IMPORTS:
            found.add(item.module.split(".")[0])
        elif isinstance(item, ast.Attribute) and item.attr in FORBIDDEN_CALLS:
            found.add(item.attr)
        elif isinstance(item, ast.Name) and item.id in FORBIDDEN_CALLS | FORBIDDEN_IMPORTS:
            found.add(item.id)
    return found


def impure_by_function(source):
    """{function ("Class.method", or "<module>" for the module level): forbidden modules it imports or uses, and
    forbidden names it reads}."""
    found = {}

    def visit(node, owner):
        for child in ast.iter_child_nodes(node):
            if isinstance(child, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                visit(child, owner + "." + child.name if owner else child.name)
            else:
                names = _names(child)
                if names:
                    found.setdefault(owner or "<module>", set()).update(names)
    visit(ast.parse(source), "")
    return found


def violations(source, exempt=frozenset()):
    """The (function, name) pairs of `source` the purity test refuses: anything impure outside the `exempt` functions;
    at the module level, only the import of a forbidden module for those functions is allowed."""
    refused = set()
    for owner, names in impure_by_function(source).items():
        if owner in exempt:
            continue
        if owner == "<module>" and exempt:
            names = {name for name in names if name not in FORBIDDEN_IMPORTS or _uses_at_module_level(source, name)}
        refused |= {(owner, name) for name in names}
    return refused


def _uses_at_module_level(source, name):
    """Whether the module level of `source` uses `name` beyond importing it."""
    tree = ast.parse(source)
    for child in tree.body:
        if isinstance(child, (ast.Import, ast.ImportFrom, ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
            continue
        if name in _names(child):
            return True
    return False


def impure(source):
    """The forbidden names of `source` outside any exemption."""
    return {name for _, name in violations(source)}


class Case:
    """One recorded judgement: the case directory and the gate."""

    def __init__(self, root, gate):
        self.root, self.gate = root, gate
        self.manifest_path = root / "manifests" / (gate + ".json")
        self.expected = (root / "expected" / (gate + ".json")).read_bytes()
        self.name = "%s/%s" % (root.name, gate)

    def manifest(self):
        return judge_io.parse_manifest(self.manifest_path.read_bytes(), str(self.root))

    def outputs(self):
        directory = self.root / "outputs"
        prefix = self.gate + "."
        return {path.name[len(prefix):]: path.read_bytes() for path in sorted(directory.glob(prefix + "*"))}

    def module(self):
        return judge_cmd.BY_GATE[self.gate]


def cases():
    return [Case(root, path.name[:-len(".json")]) for root in sorted(CASES.iterdir())
            for path in sorted((root / "manifests").glob("*.json"))]


def closure_of(library, module):
    """The rigor_py_closure whose main is `module`."""
    [name] = [name for name, main in library.closures.items() if main == module]
    return name


def hostile_runs(work):
    """(argv flags, cwd, environment) of three runs that differ in everything a pure judge must not see."""
    plain = os.path.join(work, "plain")
    hostile = os.path.join(work, "hostile")
    os.makedirs(plain)
    os.makedirs(os.path.join(hostile, "rigor_lib"))
    # A module that shadows the library and the standard library in the working directory: `-I` must not see it.
    for name in ("json.py", "os.py", os.path.join("rigor_lib", "__init__.py"), os.path.join("rigor_lib", "jsonio.py")):
        with open(os.path.join(hostile, name), "w", encoding="utf-8") as handle:
            handle.write("raise SystemExit('the working directory was imported')\n")
    junk = {"TZ": "Pacific/Chatham", "LC_ALL": "tr_TR.UTF-8", "LANG": "tr_TR.UTF-8", "HOME": "/nonexistent",
            "TMPDIR": "/nonexistent", "SOURCE_DATE_EPOCH": "1", "PYTHONPATH": hostile, "PYTHONHASHSEED": "1",
            "BUCK2_RE_INSTANCE": "x", "RIGOR_GATE": "1", "PWD": "/"}
    return [
        (["-I", "-S", "-B"], plain, {"PATH": "/usr/bin:/bin", "TZ": "UTC", "LANG": "C"}),
        (["-I", "-S", "-B"], hostile, dict(junk, PATH="/usr/bin:/bin")),
        (["-P", "-S", "-B"], plain, {"PATH": "/usr/bin:/bin", "TZ": "Asia/Kathmandu", "LANG": "C.UTF-8",
                                     "PYTHONHASHSEED": str(random.SystemRandom().randrange(1, 2 ** 32))}),
    ]


class Golden(unittest.TestCase):
    def test_every_judge_has_a_golden_case(self):
        judged = {case.manifest().gate for case in cases()}
        self.assertEqual(sorted(set(judge_cmd.BY_GATE) - judged), [])

    def test_every_case_gives_the_recorded_bytes(self):
        for case in cases():
            with self.subTest(case=case.name):
                result, outputs = judge_io.judge(case.module(), case.manifest())
                self.assertIsNotNone(result)
                self.assertEqual(result.to_json_bytes().decode(), case.expected.decode())
                self.assertEqual(outputs, case.outputs())

    def test_the_cases_cover_red_and_green(self):
        statuses = {}
        for case in cases():
            document = json.loads(case.expected)
            statuses.setdefault(document["gate"], set()).add(document["status"])
        self.assertEqual({gate: sorted(seen) for gate, seen in statuses.items()},
                         {gate: ["FAIL", "PASS"] for gate in judge_cmd.BY_GATE})


class Hostile(TempDirTestCase):
    """R3 (design 4): identical bytes from the judge's closure alone, whatever the process around it."""

    def setUp(self):
        super().setUp()
        self.library = pydeps.load_library(str(ROOT))

    def closure(self, module):
        root = self.sub("closure-" + module)
        for path in pydeps.closure_files(self.library, closure_of(self.library, module)):
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / path, target)
        return root / "gate"

    def run_judge(self, flags, cwd, env, gate_root, module, case, out):
        command = [sys.executable] + flags + ["-c", PROGRAM, str(gate_root), module, "--inputs",
                                              str(case.manifest_path), "--root", str(case.root), "--out", out]
        for name in sorted(case.outputs()):
            command += ["--output", "%s=%s.%s" % (name, out, name)]
        return subprocess.run(command, cwd=cwd, env=env, capture_output=True, text=True, timeout=300)

    def test_every_case_gives_the_same_bytes_under_a_hostile_process(self):
        closures = {}
        for case in cases():
            module = case.module().__name__.rpartition(".")[2]
            if module not in closures:
                closures[module] = self.closure(module)
            work = tempfile.mkdtemp(dir=str(self.tmp))
            for index, (flags, cwd, env) in enumerate(hostile_runs(work)):
                with self.subTest(case=case.name, run=index):
                    out = os.path.join(work, "out-%d.json" % index)
                    done = self.run_judge(flags, cwd, env, closures[module], module, case, out)
                    self.assertIn(done.returncode, (0, 1), done.stderr)
                    self.assertEqual(Path(out).read_bytes(), case.expected)
                    for name, data in case.outputs().items():
                        self.assertEqual(Path("%s.%s" % (out, name)).read_bytes(), data)

    def test_the_exit_code_is_the_status(self):
        for index, case in enumerate(cases()):
            status = json.loads(case.expected)["status"]
            out = str(self.tmp / ("%d.json" % index))
            args = SimpleNamespace(inputs=str(case.manifest_path), root=str(case.root), out=out,
                                   output=["%s=%s.%s" % (name, out, name) for name in case.outputs()])
            with self.subTest(case=case.name):
                self.assertEqual(judge_io.run(case.module(), args), 0 if status == "PASS" else 1)
                self.assertEqual(Path(out).read_bytes(), case.expected)


class Purity(unittest.TestCase):
    """A judge is a function of its manifest: it never reaches the grade driver, and no module of its closure reads a
    clock, randomness, process, network or the environment, apart from the functions judges never run (EXEMPT)."""

    def setUp(self):
        self.library = pydeps.load_library(str(ROOT))

    def test_no_judge_closure_holds_the_grade_driver(self):
        for module in sorted({m.__name__.rpartition(".")[2] for m in judge_cmd.JUDGES}):
            files = {os.path.basename(p) for p in pydeps.closure_files(self.library, closure_of(self.library, module))}
            with self.subTest(module=module):
                self.assertEqual(sorted(files & set(DRIVER)), [])

    def test_no_module_of_a_judge_closure_imports_anything_impure_or_reads_the_environment(self):
        """Every module of every judge closure (#395), not just the judge's own: a library module that reads the
        environment or the clock would change a judge's bytes only for the inputs that reach it."""
        for module in sorted({m.__name__.rpartition(".")[2] for m in judge_cmd.JUDGES}):
            for path in sorted(pydeps.closure_files(self.library, closure_of(self.library, module))):
                if not path.endswith(".py"):
                    continue
                name = os.path.basename(path)[:-3]
                with self.subTest(module=module, file=name):
                    self.assertEqual(violations(path_text(path), EXEMPT.get(name, frozenset())), set())

    def test_loading_a_judge_reads_no_working_directory_and_starts_no_process(self):
        """An exempt function run at import (`cscan.OutputRoot` with no base, #395) would run on every judgement."""
        program = "\n".join([
            "import os, subprocess, sys",
            "def refused(*args, **kwargs):",
            "    raise SystemExit('impure at import')",
            "os.getcwd = subprocess.run = subprocess.Popen = refused",
            "sys.path[:0] = [sys.argv[1]]",
            "for name in sys.argv[2:]:",
            "    __import__('rigor_lib.' + name)",
        ])
        names = sorted({m.__name__.rpartition(".")[2] for m in judge_cmd.JUDGES})
        done = subprocess.run([sys.executable, "-I", "-S", "-B", "-c", program, str(GATE_DIR)] + names,
                              capture_output=True, text=True, cwd=str(ROOT))
        self.assertEqual((done.returncode, done.stderr), (0, ""))

    def test_no_output_root_is_built_from_the_working_directory_outside_the_action(self):
        """#403: `cscan.OutputRoot` refuses to be built without a base; only `of_working_directory` (the fact action)
        reads the working directory."""
        from rigor_lib import cscan, mutants_gate
        with self.assertRaisesRegex(ValueError, "needs its base"):
            cscan.OutputRoot("v2")
        with mock.patch("os.getcwd", side_effect=AssertionError("working directory read")):
            self.assertEqual(cscan.OutputRoot.relative_only().prefixes, [("buck-out", "v2")])
            self.assertEqual(mutants_gate.OUTPUT_ROOT.prefixes, [("buck-out", "v2")])

    def test_a_manifest_of_absolute_paths_reads_no_working_directory(self):
        """#403: `rigor grade` writes absolute paths, so an in-grade judgement never reads the working directory."""
        data = judge_io.manifest_bytes("build", {"status": "/w/judges/build.status.json"})
        with mock.patch("os.getcwd", side_effect=AssertionError("working directory read")):
            self.assertEqual(judge_io.parse_manifest(data).inputs, {"status": "/w/judges/build.status.json"})

    def test_the_exemptions_name_functions_that_exist_and_are_impure(self):
        for name, functions in sorted(EXEMPT.items()):
            found = impure_by_function(path_text(os.path.join("gate", "rigor_lib", name + ".py")))
            with self.subTest(module=name):
                self.assertEqual(sorted(functions - set(found)), [])

    def test_the_check_sees_a_library_module_that_reads_the_environment(self):
        self.assertEqual(impure("import os\n\ndef rules():\n    return os.environ.get('X')\n"), {"environ"})
        self.assertEqual(impure("from time import monotonic\n"), {"time"})
        self.assertEqual(impure("import json\n\ndef f(data):\n    return json.loads(data)\n"), set())

    def test_an_exempt_module_is_still_read_outside_its_exempt_functions(self):
        """`approvals.load_resolved` and `cscan.source_refusals` are what judges call: a read of the environment added to
        either is refused, although each module has exempt functions."""
        for name, function in (("approvals", "load_resolved"), ("cscan", "source_refusals")):
            source = path_text(os.path.join("gate", "rigor_lib", name + ".py"))
            head = "def %s(" % function
            start = source.index(head)
            body = source.index(":\n", start) + 2
            changed = source[:body] + "    os.environ.get('RIGOR_X')\n" + source[body:]
            with self.subTest(module=name):
                self.assertEqual(violations(source, EXEMPT[name]), set())
                self.assertIn((function, "environ"), violations(changed, EXEMPT[name]))

    def test_the_module_level_may_not_use_what_it_imports_for_an_exempt_function(self):
        source = "import subprocess\n\ndef run():\n    return subprocess.run(['x'])\n\nDONE = subprocess.run(['y'])\n"
        self.assertEqual(violations(source, {"run"}), {("<module>", "subprocess")})
        self.assertEqual(violations(source.rsplit("DONE", 1)[0], {"run"}), set())

    def test_every_judge_has_its_closure(self):
        for module in judge_cmd.JUDGES:
            with self.subTest(module=module.__name__):
                self.assertTrue(closure_of(self.library, module.__name__.rpartition(".")[2]).startswith("judge_"))


class Interface(TempDirTestCase):
    def manifest(self, gate, inputs):
        path = self.tmp / "manifest.json"
        path.write_bytes(judge_io.manifest_bytes(gate, inputs))
        return path

    def test_the_roles_must_be_exactly_the_judges(self):
        module = judge_cmd.BY_GATE["build"]
        for gate, inputs, why in (
                ("build", {}, "roles"), ("build", {"status": "s", "extra": "e"}, "roles"),
                ("build", {"status": None}, "required"), ("tests-san", {"status": "s"}, "does not judge")):
            with self.subTest(inputs=inputs):
                with self.assertRaises(InternalError) as caught:
                    judge_io.judge(module, judge_io.parse_manifest(self.manifest(gate, inputs).read_bytes()))
                self.assertIn(why, str(caught.exception))

    def test_a_malformed_manifest_is_an_internal_error(self):
        for text in (b"[]", b'{"schema": 2, "gate": "build", "inputs": {}}', b'{"schema": 1, "gate": "build"}',
                     b'{"schema": 1, "gate": "build", "inputs": {"status": 3}}',
                     b'{"schema": 1, "gate": "build", "inputs": {"status": ""}}'):
            with self.subTest(text=text):
                with self.assertRaises(InternalError):
                    judge_io.parse_manifest(text)

    def test_relative_paths_are_taken_from_the_root(self):
        manifest = judge_io.parse_manifest(judge_io.manifest_bytes("build", {"status": "a/s.json"}), "/r")
        self.assertEqual(manifest.path("status"), "/r/a/s.json")
        manifest = judge_io.parse_manifest(judge_io.manifest_bytes("build", {"status": "/abs/s.json"}), "/r")
        self.assertEqual(manifest.path("status"), "/abs/s.json")

    def test_the_driver_metadata_goes_beside_the_judges_and_never_over_it(self):
        result = GateResult("build", [], {"targets": ["//a:b"], "release": {"exit_code": 0}})
        both = judge_io.merged(result, {"release": {"executed_actions": 3}, "executed_actions": 3})
        self.assertEqual(both.metadata, {"targets": ["//a:b"], "release": {"exit_code": 0, "executed_actions": 3},
                                         "executed_actions": 3})
        self.assertEqual(result.metadata, {"targets": ["//a:b"], "release": {"exit_code": 0}})
        for driver in ({"targets": []}, {"release": {"exit_code": 1}}):
            with self.subTest(driver=driver):
                with self.assertRaises(InternalError):
                    judge_io.merged(result, driver)
        self.assertIsNone(judge_io.merged(None, {"seconds": 1}))

    def test_a_judge_may_not_return_another_gate_or_undeclared_outputs(self):
        manifest = judge_io.Manifest("build", {"status": "s"})
        for answer in (GateResult("tests-san", [], {}), (GateResult("build", [], {}), {"table": b""}), "PASS"):
            module = SimpleNamespace(__name__="fake", GATES=("build",), ROLES={"status": judge_io.REQUIRED},
                                     judge=lambda m, answer=answer: answer)
            with self.subTest(answer=answer):
                with self.assertRaises(InternalError):
                    judge_io.judge(module, manifest)

    def test_rigor_judge_writes_the_result_and_exits_with_its_status(self):
        status = self.tmp / "status.json"
        status.write_bytes(jsonio.canonical_dumps({"query": "ok", "targets": [], "modes": {}}))
        out = self.tmp / "build.json"
        done = subprocess.run([sys.executable, "-I", "-B", str(RIGOR), "judge", "build", "--inputs",
                               str(self.manifest("build", {"status": str(status)})), "--out", str(out)],
                              capture_output=True, text=True, env=base_env())
        self.assertEqual(done.returncode, 1, done.stderr)
        self.assertEqual(json.loads(out.read_bytes())["findings"], [finding("no-results-targets")])

    def test_rigor_judge_leaves_an_internal_error_result_for_a_broken_input(self):
        out = self.tmp / "build.json"
        out.write_text('{"status": "PASS"}')
        done = subprocess.run([sys.executable, "-I", "-B", str(RIGOR), "judge", "build", "--inputs",
                               str(self.manifest("build", {"status": str(self.tmp / "missing.json")})), "--out",
                               str(out)], capture_output=True, text=True, env=base_env())
        self.assertEqual(done.returncode, 2)
        document = json.loads(out.read_bytes())
        self.assertEqual((document["gate"], document["status"], document["findings"][0]["rule"]),
                         ("build", "FAIL", "internal-error"))

    def test_not_run_leaves_no_result(self):
        task = self.tmp / "task.toml"
        task.write_text('id = "t"\nallowed = ["**"]\nrole = "test-author"\n', encoding="utf-8")
        out = self.tmp / "stub.json"
        out.write_text("stale")
        args = SimpleNamespace(inputs=str(self.manifest("tests-stub", {
            "task": str(task), "release": None, "san": None, "expected": "e", "previous": "p"})),
            root=None, out=str(out), output=[])
        self.assertEqual(judge_io.run(judge_cmd.BY_GATE["tests-stub"], args), judge_io.EXIT_FAIL)
        self.assertFalse(out.exists())

    def test_the_grade_reads_back_the_manifest_it_wrote(self):
        g = SimpleNamespace(work=str(self.tmp))
        status = grade_judge.write_plan(g, "build", "status", {"query": "failed", "targets": [], "modes": {}})
        result = grade_judge.run(g, judge_cmd.BY_GATE["build"], {"status": status}, {"stderr_tail": "boom"})
        self.assertEqual((result.findings, result.metadata), ([finding("query-failed")], {"stderr_tail": "boom"}))
        written = judge_io.parse_manifest((self.tmp / "judges" / "build.json").read_bytes())
        self.assertEqual(written, judge_io.Manifest("build", {"status": status}))


if __name__ == "__main__":
    unittest.main()
