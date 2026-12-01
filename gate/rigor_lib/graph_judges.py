"""Stage J1 of the graph engine (#364, docs/design/grade-graph.md 2.4): every judgement of the gates up to `tests-stub` as
a cached Buck2 action, in one `buck2 build`.

For each `graph_plan.Judging` the generated package `gate-judges` gets one `rigor_judge` target (rules/grade_graph.bzl).
Every role's file is copied into the package as `in/<sha256>` (so no file of a role is ever named `BUCK` there, and a file
two roles share is one input). Where each one goes in the action's input directory is the judge's layout document
(`judge_io.layout_bytes`, itself an `in/<sha256>`): `<role>/<its name>` for a file role, the tree under `<role>/` for a
directory role, its empty directories included; the action makes the directory from it (`judge_io.lay_out`) and judges
a manifest relative to it. So the action key holds the judge's closure, the names and bytes of the files and nothing of
the grading's own paths, and the same judgement of the same evidence is the same action in every grade. The names of
the product's files are only in the document: the BUCK file holds digests and the gate's own names (`_text` writes
Starlark strings), and Buck2 never handles a path made of them (a name Starlark or Buck2 cannot hold, an emoji or a
backslash, is judged as in process: canary `odd-file-names`). The action empties its input directory when done, and
the product's directory is laid out from the clone (`product_files`), never read in the tree, whose every open Buck2's
file watcher sees. The third-party lists are the closure's own resources
(`third_party`), never a copy of the grader's checkout. A role's path that does not exist is named all the same and
laid out as nothing, as the in-process judge would find nothing there. A file a loader reads next to a role's file
(`SIBLINGS`: `facts_policy.load_policy` reads the `ram-budget.toml` next to the policy) is laid out next to it, so it is
an input of the action like the role's file.

`<work>/judges/<gate>.json` still records, with the grading's paths, the manifest the in-process engine would judge.
"""

import hashlib
import os

from rigor_lib import facts_third_party, grade_build, grade_context, grade_judge, grade_packages, grade_tree, jsonio
from rigor_lib import judge_io, ram_budget
from rigor_lib.errors import InternalError

LOAD_LINE = 'load("@gate//rules:grade_graph.bzl", "rigor_judge")\n'
INPUTS = "in"
EVENTS = "j1.events.pb.zst"   # J1's event log, in `<work>/judges/`: `buck2 log what-ran` reads what J1 ran
THIRD_PARTY = "third_party"
SIBLINGS = (ram_budget.FILE_NAME,)
_CLOSURE = "gate//gate/rigor_lib:"
# The `rigor_py_closure` of each judge module (gate/rigor_lib/BUCK).
CLOSURES = {
    "applicability_judge": "judge_applicability", "buckfiles_judge": "judge_buckfiles", "build_judge": "judge_build",
    "contract_judge": "judge_contract", "decoupling_judge": "judge_decoupling", "layering_judge": "judge_layering",
    "modes_judge": "judge_mode_divergence", "sanitizer_tests_judge": "judge_tests_sanitizer",
    "semantic_judge": "judge_semantic_suppressions", "structure_judge": "judge_structure",
    "suppressions_judge": "judge_suppressions", "symbols_judge": "judge_symbols", "tests_judge": "judge_tests",
    "tests_stub_judge": "judge_tests_stub",
}
_TAIL = 2000


def target_name(gate):
    return "j_" + gate.replace("-", "_")


def _tree(directory):
    """([(path relative to `directory`, absolute path) of every file], [every empty directory, relative]); a symlink is
    an internal error (no evidence the gate copies is one)."""
    files, empty = [], []
    for base, dirs, names in os.walk(directory):
        dirs.sort()
        for name in sorted(dirs) + sorted(names):
            if os.path.islink(os.path.join(base, name)):
                raise InternalError("a symlink in a judge's input: %s" % os.path.join(base, name))
        relative = os.path.relpath(base, directory).replace(os.sep, "/")
        prefix = "" if relative == "." else relative + "/"
        files.extend((prefix + name, os.path.join(base, name)) for name in sorted(names))
        if not dirs and not names and relative != ".":
            empty.append(relative)
    return files, empty


def product_files(g):
    """{product path: bytes} of the head tree's product directory, read from the clone (`g.src`) and checked against
    the digests `assemble` recorded, never from the tree: Buck2's file watcher sees every file opened there and fails
    its next command on a name it cannot hold (canary `odd-file-names`)."""
    recorded = grade_context.product_files(g.tree)
    if recorded is None:
        raise InternalError("the product files of %s were not recorded" % g.tree)
    entries = [entry for entry in grade_tree.list_tree(g.src, g.head) if entry.path.decode("utf-8", "replace") in recorded]
    found = dict(zip((entry.path.decode("utf-8") for entry in entries), grade_tree.read_blobs(g.src, entries)))
    if sorted(found) != sorted(recorded) or any(jsonio.sha256_hex(found[path]) != recorded[path] for path in recorded):
        raise InternalError("the product files of the clone are not those assemble wrote")
    return found


class Package:
    """The text of `gate-judges` and the files it holds (module docstring). `product` is (the product's directory,
    {path: bytes} of its files, or a function that returns them): a role that is that directory is laid out from it."""

    def __init__(self, product=None):
        self.blobs = {}    # sha256 -> bytes
        self.calls = []
        self.product = product

    def _source(self, path):
        return self._stored(jsonio.read_bytes(path))

    def _stored(self, data):
        digest = hashlib.sha256(data).hexdigest()
        self.blobs[digest] = data
        return digest

    def _siblings(self, gate, role, value):
        """{laid-out path: source} of the `SIBLINGS` next to the file of `role`."""
        found = {}
        for name in SIBLINGS:
            path = os.path.join(os.path.dirname(value), name)
            if os.path.basename(value) == name or not os.path.lexists(path):
                continue
            if os.path.islink(path) or not os.path.isfile(path):
                raise InternalError("%s: %s: not a regular file" % (gate, path))
            found[role + "/" + name] = self._source(path)
        return found

    def _is_product(self, value):
        return self.product is not None and os.path.realpath(value) == os.path.realpath(self.product[0])

    def _product(self):
        directory, files = self.product
        if callable(files):
            self.product = directory, files()
        return self.product[1]

    def add(self, judging):
        """One `rigor_judge` for `judging`; returns its roles as the action's manifest names them."""
        roles, files, empty, third_party = {}, {}, [], None
        for role, value in sorted(judging.roles.items()):
            if value is None:
                roles[role] = None
            elif role == THIRD_PARTY:
                if os.path.realpath(value) != os.path.realpath(facts_third_party.DEFAULT_DIR):
                    raise InternalError("%s: the third-party lists are the gate's, not %s" % (judging.gate, value))
                roles[role] = third_party = THIRD_PARTY
            elif self._is_product(value):
                roles[role] = role
                files.update((role + "/" + path, self._stored(data)) for path, data in sorted(self._product().items()))
                if not self._product():
                    empty.append(role)
            elif os.path.isdir(value) and not os.path.islink(value):
                roles[role] = role
                found, hollow = _tree(value)
                files.update((role + "/" + path, self._source(source)) for path, source in found)
                empty.extend(role + "/" + path for path in hollow)
                if not found and not hollow:
                    empty.append(role)
            else:
                roles[role] = role + "/" + os.path.basename(value)
                if os.path.lexists(value):
                    if not os.path.isfile(value) or os.path.islink(value):
                        raise InternalError("%s: role %s is neither a file nor a directory: %s" % (judging.gate, role, value))
                    files[roles[role]] = self._source(value)
                files.update(self._siblings(judging.gate, role, value))
        closure = CLOSURES.get(judging.module.__name__.rpartition(".")[2])
        if closure is None:
            raise InternalError("no judge closure for %s" % judging.module.__name__)
        layout = self._stored(judge_io.layout_bytes(judging.gate, roles, files, empty, third_party))
        self.calls.append("rigor_judge(\n    name = %s,\n    gate = %s,\n    closure = %s,\n    layout = %s,\n"
                          "    blobs = %s,\n    third_party = %s,\n    outputs = %s,\n)\n" % (
                              _text(target_name(judging.gate)), _text(judging.gate), _text(_CLOSURE + closure),
                              _text(_path(layout)), _text(sorted({_path(d) for d in files.values()})),
                              "True" if third_party else "False", _text(list(judging.outputs))))
        return roles

    def files(self):
        """[(path in the package, bytes)], the BUCK file first."""
        return [(grade_packages.BUILD_FILE, (LOAD_LINE + "\n" + "\n".join(self.calls)).encode("utf-8"))] + [
            (_path(digest), data) for digest, data in sorted(self.blobs.items())]


def _path(digest):
    return "%s/%s" % (INPUTS, digest)


def _text(value):
    """`value` as Starlark: lists and dicts of strings (`grade_packages.starlark_string`); null is None."""
    if value is None:
        return "None"
    if isinstance(value, dict):
        return "{%s}" % ", ".join("%s: %s" % (_text(k), _text(v)) for k, v in sorted(value.items()))
    if isinstance(value, list):
        return "[%s]" % ", ".join(_text(v) for v in value)
    return grade_packages.starlark_string(value)


def run(g, judgings, uncached):
    """J1 over `judgings` ({gate: Judging}): {gate: (GateResult or None, error text or None, {output: path})}. A gate
    whose action did not succeed gets an error text that says so (the grade fails closed on it at that gate's turn)."""
    if not judgings:
        return {}
    package = Package((grade_context.product_dir(g.tree), lambda: product_files(g)))
    for gate, judging in sorted(judgings.items()):
        grade_judge.manifest_record(g, gate, judging.roles)
        package.add(judging)
    grade_packages.write(g.tree, grade_packages.JUDGES, package.files())
    labels = {gate: grade_packages.label("//%s:%s" % (grade_packages.JUDGES, target_name(gate)), g.tree)
              for gate in judgings}
    wanted = []
    for gate, judging in sorted(judgings.items()):
        wanted.append(labels[gate])
        wanted.extend("%s[%s]" % (labels[gate], name) for name in judging.outputs)
    report = grade_judge.work_path(g, "build-report-j1.json")
    events = grade_judge.work_path(g, EVENTS)
    flags = ["--no-remote-cache"] if uncached else []
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", "toolchains//:linux_release",
                                                 "--keep-going", "--build-report", report, "--event-log", events]
                                        + flags + wanted, compiles=False)
    results = grade_build.read_report(report, g.tree) or {}
    return {gate: _judgement(g, gate, judgings[gate], results.get(labels[gate]), code, err) for gate in judgings}


def _judgement(g, gate, judging, entry, code, err):
    if entry is None or entry.get("success") != "SUCCESS":
        return None, "InternalError: the judge action of %s failed (buck2 exit %d): %s" % (gate, code, err[-_TAIL:]), {}
    path = grade_build.output_path(g.tree, gate, entry)
    if path is None:
        return None, "InternalError: the judge action of %s left no judgement" % gate, {}
    result, error = judge_io.read_judgement(jsonio.read_bytes(path), gate)
    outputs = {}
    for name in judging.outputs:
        made = entry.get("outputs", {}).get(name, [])
        if error is None and result is not None:
            outputs[name] = grade_build.output_path(g.tree, gate, {"outputs": {"DEFAULT": made}})
    return result, error, outputs
