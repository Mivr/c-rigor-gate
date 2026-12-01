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

from rigor_lib import facts_third_party, grade_build, grade_context, grade_judge, grade_packages, grade_tree, graph_evidence
from rigor_lib import jsonio, judge_io, ram_budget
from rigor_lib.errors import InternalError

LOAD_LINE = 'load("@gate//rules:grade_graph.bzl", "rigor_judge")\n'
INPUTS = "in"
BUILD_NOT_RUN = -1   # the exit code a judgement names when its build never ran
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
    # part (b): the gates after `tests-stub` (graph_later)
    "fuzz_gate": "judge_fuzz", "mutants_judge": "judge_mutants", "oracle_judge": "judge_oracle",
    "perf_targets_judge": "judge_perf", "sim_judge": "judge_sim", "witness_judge": "judge_witness_tests",
}
_TAIL = 2000


class Recorded(Exception):
    """An internal error a judge action recorded (or a build of judges could not judge): `recorded` is the `error` of
    the gate's result, the text the in-process engine writes for the same exception (`judge_io.error_text`)."""

    def __init__(self, text):
        super().__init__(text)
        self.recorded = text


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
        after = dict(judging.after or {})
        if any(roles.get(role, "") is not None for role in after):
            raise InternalError("%s: a role laid out from another judge must be null: %s" % (judging.gate, sorted(after)))
        if any(judge_io.AFTER.get((judging.gate, role)) != gate for role, gate in after.items()):
            raise InternalError("%s: no role of it is laid out from %s" % (judging.gate, after))
        layout = self._stored(judge_io.layout_bytes(judging.gate, roles, files, empty, third_party))
        self.calls.append("rigor_judge(\n    name = %s,\n    gate = %s,\n    closure = %s,\n    layout = %s,\n"
                          "    blobs = %s,\n    third_party = %s,\n    outputs = %s,\n%s)\n" % (
                              _text(target_name(judging.gate)), _text(judging.gate), _text(_CLOSURE + closure),
                              _text(_path(layout)), _text(sorted({_path(d) for d in files.values()})),
                              "True" if third_party else "False", _text(list(judging.outputs)),
                              "    after = %s,\n" % _text({role: ":" + target_name(gate) for role, gate in after.items()})
                              if after else ""))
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


class Judges:
    """The judges of one grading over its stages (graph step 9): `add` puts judgings into `gate-judges` (written again
    with all it held, so a judge's target, and so its key, never depends on the stage that builds it) and returns the
    labels to build; `read` takes their judgements from the report of the build that built them."""

    def __init__(self, g, tree=None):
        self.g, self.tree = g, g.tree if tree is None else tree
        self.package = Package()
        self.judgings, self.labels = {}, {}

    def add(self, judgings):
        """Add `judgings` ({gate: Judging}); returns the labels to build (each judge and its declared outputs)."""
        if not judgings:
            return []
        if self.package.product is None:
            self.package.product = (grade_context.product_dir(self.g.tree), lambda: product_files(self.g))
        wanted = []
        for gate, judging in sorted(judgings.items()):
            if gate in self.judgings:
                raise InternalError("the graph engine judges %s twice" % gate)
            grade_judge.manifest_record(self.g, gate, judging.roles)
            self.package.add(judging)
            self.judgings[gate] = judging
            self.labels[gate] = grade_packages.label("//%s:%s" % (grade_packages.JUDGES, target_name(gate)), self.tree)
            wanted.append(self.labels[gate])
            wanted.extend("%s[%s]" % (self.labels[gate], name) for name in judging.outputs)
        if grade_packages.exists(self.tree, grade_packages.JUDGES):
            grade_packages.remove(self.tree, grade_packages.JUDGES)
        grade_packages.write(self.tree, grade_packages.JUDGES, self.package.files())
        return wanted

    def read(self, gates, stage):
        """{gate: (GateResult or None, error text or None, {output: path})} of `gates` from the build `stage`
        (graph_evidence.Stage) that built them."""
        code = BUILD_NOT_RUN if stage.code is None else stage.code
        return {gate: _judgement(self.g, gate, self.judgings[gate], stage.report.get(self.labels[gate]), code,
                                 stage.stderr, self.tree) for gate in gates}


def run(g, judgings, uncached):
    """J1 over `judgings` alone, in one `buck2 build` of their judges (the stages of graph_engine build them beside the
    evidence of a later gate; this is that build without any)."""
    if not judgings:
        return {}
    judges = Judges(g)
    labels = judges.add(judgings)
    stage = graph_evidence.Stage(g.tree, grade_judge.work_path(g, ""), uncached, "j1")
    stage.build([], labels)
    return judges.read(sorted(judgings), stage)


def _judgement(g, gate, judging, entry, code, err, tree):
    if entry is None or entry.get("success") != "SUCCESS":
        return None, "InternalError: the judge action of %s failed (buck2 exit %d): %s" % (gate, code, err[-_TAIL:]), {}
    path = grade_build.output_path(tree, gate, entry)
    if path is None:
        return None, "InternalError: the judge action of %s left no judgement" % gate, {}
    result, error = judge_io.read_judgement(jsonio.read_bytes(path), gate)
    outputs = {}
    for name in judging.outputs:
        made = entry.get("outputs", {}).get(name, [])
        if error is None and result is not None:
            outputs[name] = grade_build.output_path(tree, gate, {"outputs": {"DEFAULT": made}})
    return result, error, outputs
