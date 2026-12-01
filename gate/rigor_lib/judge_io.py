"""The judge interface (#359, docs/judges.md): a manifest of files in, one `GateResult` out.

A judge is a module with `GATES` (the gate ids it judges), `ROLES` ({role: REQUIRED | OPTIONAL}) and
`judge(manifest)`, which returns a GateResult, None (NOT_RUN), or `(GateResult, {name: bytes})` when the module also
declares `OUTPUTS` (files it makes for later gates, e.g. the applicability table). A judge reads only the manifest's
files: no Buck2, no git, no clock, no environment, no randomness, and it writes nothing itself.

The manifest is JSON: `{"schema": 1, "gate": ID, "inputs": {role: path or null}}`. Every role of the judge must be
present, and only those; OPTIONAL roles may be null. A relative path is taken relative to `root` (default: the current
directory). `rigor grade` writes absolute paths and calls the judge in process (grade_judge); `rigor judge` and the
Buck2 action of graph step 9 run the same function from the command line (`main`).

The driver adds the metadata a judge cannot know (seconds, action counts, Buck2's stderr): `merged` puts it beside the
judge's own keys, and a key both set is an internal error.
"""

import argparse
import copy
import hashlib
import os
import re
import shutil
import sys
from dataclasses import dataclass

from rigor_lib import jsonio
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding

SCHEMA = 1
REQUIRED = "required"
OPTIONAL = "optional"
EXIT_PASS, EXIT_FAIL, EXIT_ERROR = 0, 1, 2
LAYOUT_KEYS = ("empty", "files", "gate", "roles", "schema", "third_party")
_DIGEST = re.compile(r"[0-9a-f]{64}")


@dataclass(frozen=True)
class Manifest:
    gate: str
    inputs: dict

    def optional(self, role):
        """The path of `role`, or None when the manifest leaves it null."""
        if role not in self.inputs:
            raise InternalError("%s: the manifest has no role %r" % (self.gate, role))
        return self.inputs[role]

    def path(self, role):
        """The path of a role that must be given."""
        value = self.optional(role)
        if value is None:
            raise InternalError("%s: the manifest leaves %r null" % (self.gate, role))
        return value

    def data(self, role):
        """The JSON document of `role` (a plan or status file the driver wrote)."""
        return jsonio.strict_loads(jsonio.read_bytes(self.path(role)))


def manifest_bytes(gate, inputs):
    """The manifest of `gate` over {role: absolute path or None}, as canonical JSON."""
    return jsonio.canonical_dumps({"schema": SCHEMA, "gate": gate, "inputs": dict(inputs)})


def _resolved(root, value):
    """`value` taken from `root`; the working directory is read only for a relative path without a root (`rigor judge`
    from a shell): `rigor grade` writes absolute paths (#403)."""
    if value is None or os.path.isabs(value):
        return value
    return os.path.join(os.getcwd() if root is None else root, value)


def parse_manifest(data, root=None):
    """A Manifest from its bytes; a malformed one is an internal error."""
    document = jsonio.strict_loads(data)
    if not isinstance(document, dict) or set(document) != {"schema", "gate", "inputs"}:
        raise InternalError("a judge manifest is an object with exactly schema, gate and inputs")
    if document["schema"] != SCHEMA or type(document["schema"]) is not int:
        raise InternalError("unsupported judge manifest schema: %r" % (document["schema"],))
    inputs = document["inputs"]
    if not isinstance(document["gate"], str) or not isinstance(inputs, dict):
        raise InternalError("odd judge manifest: gate must be a string and inputs an object")
    for role, value in inputs.items():
        if value is not None and (not isinstance(value, str) or not value):
            raise InternalError("%s: role %r must be a path or null" % (document["gate"], role))
    return Manifest(document["gate"], {role: _resolved(root, value) for role, value in inputs.items()})


def check_roles(module, manifest):
    """The manifest fits the judge: its gate is one the module judges, its roles are exactly the module's, and every
    REQUIRED role has a path."""
    if manifest.gate not in module.GATES:
        raise InternalError("%s does not judge the gate %r" % (module.__name__, manifest.gate))
    if set(manifest.inputs) != set(module.ROLES):
        raise InternalError("%s: roles %s, the judge takes %s" % (manifest.gate, sorted(manifest.inputs),
                                                                   sorted(module.ROLES)))
    for role, kind in sorted(module.ROLES.items()):
        if kind == REQUIRED and manifest.inputs[role] is None:
            raise InternalError("%s: role %r is required" % (manifest.gate, role))


def judge(module, manifest):
    """(GateResult or None, {output name: bytes}) of `module` over `manifest`."""
    check_roles(module, manifest)
    answer = module.judge(manifest)
    outputs = {}
    if isinstance(answer, tuple):
        answer, outputs = answer
    declared = tuple(getattr(module, "OUTPUTS", ()))
    if answer is not None and (not isinstance(answer, GateResult) or answer.gate != manifest.gate):
        raise InternalError("%s: the judge returned %r" % (manifest.gate, answer))
    if (answer is None and outputs) or (answer is not None and sorted(outputs) != sorted(declared)):
        raise InternalError("%s: outputs %s, the judge declares %s" % (manifest.gate, sorted(outputs), sorted(declared)))
    return answer, outputs


def _merge(into, extra, where):
    for key, value in extra.items():
        if isinstance(value, dict) and isinstance(into.get(key), dict):
            _merge(into[key], value, where + (key,))
        elif key in into:
            raise InternalError("metadata %s: the judge and the driver both set it" % ".".join(where + (key,)))
        else:
            into[key] = value


def merged(result, driver):
    """`result` with the driver's metadata (`driver`: nested dicts) beside the judge's own."""
    if result is None or not driver:
        return result
    metadata = copy.deepcopy(result.metadata)
    _merge(metadata, driver, ())
    return GateResult(result.gate, result.findings, metadata)


def _named_outputs(items):
    named = {}
    for item in items:
        name, sep, path = item.partition("=")
        if not sep or not name or not path or name in named:
            raise InternalError("--output wants distinct NAME=PATH, got %r" % item)
        named[name] = path
    return named


def parser(prog):
    parsed = argparse.ArgumentParser(prog=prog, allow_abbrev=False)
    add_arguments(parsed)
    return parsed


def add_arguments(parsed):
    parsed.add_argument("--inputs", required=True, metavar="MANIFEST", help="the judge manifest (docs/judges.md)")
    parsed.add_argument("--root", help="relative manifest paths are taken from here (default: the current directory)")
    parsed.add_argument("--out", required=True, help="the result file (the gate's GateResult)")
    parsed.add_argument("--output", action="append", default=[], metavar="NAME=PATH",
                        help="where to write an output the judge declares (applicability: table)")


def run(module, args):
    """Judge, write the result (and the declared outputs); 0 PASS, 1 FAIL or NOT_RUN (no result file)."""
    manifest = parse_manifest(jsonio.read_bytes(args.inputs), args.root)
    named = _named_outputs(args.output)
    result, outputs = judge(module, manifest)
    if result is None:
        _discard(args.out)
        print("%s NOT_RUN" % manifest.gate)
        return EXIT_FAIL
    if sorted(named) != sorted(outputs):
        raise InternalError("%s: --output %s, the judge makes %s" % (manifest.gate, sorted(named), sorted(outputs)))
    for name in sorted(outputs):
        jsonio.write_atomic(named[name], outputs[name])
    jsonio.write_atomic(args.out, result.to_json_bytes())
    print("%s %s (%d findings)" % (manifest.gate, result.status, len(result.findings)))
    return EXIT_PASS if result.status == "PASS" else EXIT_FAIL


def _discard(path):
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass


def failed(gate, exc):
    """The result an internal error leaves, as `rigor grade` records it."""
    return GateResult(gate, [finding("internal-error")], {"error": "%s: %s" % (type(exc).__name__, exc)})


OUTCOME_RESULT, OUTCOME_NOT_RUN, OUTCOME_ERROR = "result", "not-run", "error"


def error_text(exc):
    """How a grade records an exception in the `error` of an `internal-error` result (`failed`, grade.run_gates)."""
    return "%s: %s" % (type(exc).__name__, exc)


def judgement_bytes(result, error=None):
    """The document the judge action of graph step 9 writes (rules/grade_graph.bzl `rigor_judge`): the outcome, and the
    GateResult as its file would hold it, or the error text."""
    if error is not None:
        return jsonio.canonical_dumps({"outcome": OUTCOME_ERROR, "error": error})
    if result is None:
        return jsonio.canonical_dumps({"outcome": OUTCOME_NOT_RUN})
    return jsonio.canonical_dumps({"outcome": OUTCOME_RESULT, "result": jsonio.strict_loads(result.to_json_bytes())})


def read_judgement(data, gate):
    """(GateResult or None, error text or None) of a judgement document of `gate`; a malformed one is an internal
    error."""
    document = jsonio.strict_loads(data)
    outcome = document.get("outcome") if isinstance(document, dict) else None
    if outcome == OUTCOME_NOT_RUN and set(document) == {"outcome"}:
        return None, None
    if outcome == OUTCOME_ERROR and set(document) == {"outcome", "error"} and isinstance(document["error"], str):
        return None, document["error"]
    result = document.get("result") if outcome == OUTCOME_RESULT and set(document) == {"outcome", "result"} else None
    if not isinstance(result, dict) or set(result) != {"gate", "status", "findings", "metadata"} \
            or result["gate"] != gate or not isinstance(result["findings"], list) \
            or not isinstance(result["metadata"], dict):
        raise InternalError("%s: a malformed judgement document" % gate)
    judged = GateResult(gate, result["findings"], result["metadata"])
    if judged.status != result["status"]:
        raise InternalError("%s: a judgement document whose status is not its findings'" % gate)
    return judged, None


def layout_bytes(gate, roles, files, empty, third_party):
    """The layout document of a judge action (`lay_out`): {"files": {path: sha256}, "empty": [path], "roles": {role:
    path or None}, "third_party": path or None}, paths relative to the input directory."""
    return jsonio.canonical_dumps({"empty": sorted(empty), "files": dict(files), "gate": gate, "roles": dict(roles),
                                   "schema": SCHEMA, "third_party": third_party})


def _inside(root, path):
    if not isinstance(path, str) or path == "" or "\x00" in path or path.startswith("/") or any(
            part in ("", ".", "..") for part in path.split("/")):
        raise InternalError("odd path in a judge layout: %r" % (path,))
    return os.path.join(root, path)


def lay_out(data, blobs, third_party, root):
    """The input directory `root` of a judge action (graph step 9, rules/grade_graph.bzl `rigor_judge`), made from its
    layout document (`layout_bytes`): each file copied from `blobs/<sha256>` after its bytes are checked against the
    digest, each empty directory made, the closure's third-party lists (`third_party`) copied to their path. Returns
    the Manifest. The names of the product's files are only in the document, never in a BUCK file or a Buck2 path. A
    malformed layout is an internal error that fails the action (nothing is cached)."""
    document = jsonio.strict_loads(data)
    if not isinstance(document, dict) or tuple(sorted(document)) != LAYOUT_KEYS or document["schema"] != SCHEMA:
        raise InternalError("odd judge layout")
    os.makedirs(root, exist_ok=True)
    for path, digest in sorted(document["files"].items()):
        if not isinstance(digest, str) or not _DIGEST.fullmatch(digest):
            raise InternalError("odd digest in a judge layout: %r" % (digest,))
        target = _inside(root, path)
        content = jsonio.read_bytes(os.path.join(blobs, digest))
        if hashlib.sha256(content).hexdigest() != digest:
            raise InternalError("the input %s does not have its digest" % digest)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "xb") as handle:
            handle.write(content)
    for path in document["empty"]:
        os.makedirs(_inside(root, path), exist_ok=True)
    if document["third_party"] is not None:
        if third_party is None:
            raise InternalError("the judge layout wants the third-party lists, the action has none")
        shutil.copytree(third_party, _inside(root, document["third_party"]))
    return parse_manifest(manifest_bytes(document["gate"], document["roles"]), root)


def action_parser(prog):
    parsed = argparse.ArgumentParser(prog=prog, allow_abbrev=False)
    parsed.add_argument("--layout", required=True, help="the layout document (`layout_bytes`)")
    parsed.add_argument("--blobs", required=True, help="the directory of the input files, each named by its sha256")
    parsed.add_argument("--third-party", help="the closure's third-party lists")
    parsed.add_argument("--root", required=True, help="the input directory to make (and empty after judging)")
    parsed.add_argument("--out", required=True, help="the judgement document")
    parsed.add_argument("--output", action="append", default=[], metavar="NAME=PATH")
    parsed.add_argument("--after", action="append", default=[], metavar="ROLE=PATH",
                        help="the judgement document of another judge action, laid out as ROLE (`after_role`)")
    return parsed


# (judge's gate, role) -> the gate whose judgement document that role may be laid out from (`after_role`).
AFTER = {("mutants-witness", "head"): "mutants"}


def after_role(manifest, root, role, data):
    """`manifest` with `role` (null in the layout) given the result of another judge action from its judgement document
    `data` (`judgement_bytes`): the GateResult file, as the grade writes it before the driver's metadata, at
    `<role>/<gate>.json` under `root`; null when that judge did not judge (NOT_RUN or an internal error), as the grade
    names no result of a gate that has none. Only the pairs of `AFTER`, and only a document of the gate it names: the
    J2 batch gives `mutants-witness` the head's `mutants` result this way when both are judged in one build (graph
    step 9 (b), rules/grade_graph.bzl `after`)."""
    gate = AFTER.get((manifest.gate, role))
    if gate is None or role not in manifest.inputs or manifest.inputs[role] is not None:
        raise InternalError("%s: the layout leaves no role %r for another judge's result" % (manifest.gate, role))
    result, error = read_judgement(data, gate)
    if result is None or error is not None:
        return manifest
    path = os.path.join(_inside(root, role), gate + ".json")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "xb") as handle:
        handle.write(result.to_json_bytes())
    return Manifest(manifest.gate, dict(manifest.inputs, **{role: path}))


def action(module, argv):
    """The judge of graph step 9's action: `run`, except that every outcome is a document (`judgement_bytes`) and the
    exit is 0, so the action succeeds and is cached for NOT_RUN, FAIL and an internal error alike: the judge is a
    function of its inputs, so the same inputs give the same document. Every declared output is written (empty when
    the judge made none), as the action declares them. The input directory `--root` is made first (`lay_out`) and
    emptied last: it is an output of the action, and Buck2 cannot hold every name a product file may have. Only a
    layout that cannot be made and a `MemoryError` are no judgement: they propagate and fail the action, which Buck2
    never caches."""
    args = action_parser(module.__name__).parse_args(argv)
    named = _named_outputs(args.output)
    manifest = lay_out(jsonio.read_bytes(args.layout), args.blobs, args.third_party, args.root)
    for role, path in sorted(_named_outputs(args.after).items()):
        manifest = after_role(manifest, args.root, role, jsonio.read_bytes(path))
    made = {}
    try:
        result, made = judge(module, manifest)
        if result is not None and sorted(named) != sorted(made):
            raise InternalError("%s: --output %s, the judge makes %s" % (manifest.gate, sorted(named), sorted(made)))
        document = judgement_bytes(result)
    except MemoryError:
        raise
    except Exception as exc:  # fail closed, as `rigor grade` records it
        made, document = {}, judgement_bytes(None, error_text(exc))
    for name in sorted(named):
        jsonio.write_atomic(named[name], made.get(name, b""))
    jsonio.write_atomic(args.out, document)
    shutil.rmtree(args.root)
    os.makedirs(args.root)
    return EXIT_PASS


def main(module, argv):
    """`run` from a command line (`python3 -I -S -B` over the judge's closure); an error is exit 2 and an
    `internal-error` result for the gate the manifest names."""
    args = parser(module.__name__).parse_args(argv)
    try:
        return run(module, args)
    except Exception as exc:  # fail closed, as `rigor` does
        print("judge: internal error: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
        gate = module.GATES[0] if len(module.GATES) == 1 else None
        try:
            gate = parse_manifest(jsonio.read_bytes(args.inputs), args.root).gate
        except Exception:  # the manifest itself is what failed
            pass
        if gate is None:
            _discard(args.out)
        else:
            jsonio.write_atomic(args.out, failed(gate, exc).to_json_bytes())
        return EXIT_ERROR
