"""Signed sign-offs (approvals). Verified with `ssh-keygen -Y verify`; see docs/gate.md.

An approval is a canonical JSON file `<sha256>.json` (named by the hash of its bytes) with an
SSH signature `<sha256>.json.sig` made in the namespace `c-rigor-gate`. The signing key must
be listed in the gate's `allowed_signers`. Approvals live outside the graded repository.

An approval of a kind that loosens a check (every kind not in TIGHTENING_KINDS) also needs a human
countersignature `<sha256>.json.human.sig`, made in the namespace `c-rigor-gate-human` by a key of the
gate's `human_signers` file (#270). Agent roles sign tightening only.
"""

import os
import re
import subprocess
import tomllib
from dataclasses import dataclass

from rigor_lib import jsonio, ledger as ledger_lib, paths
from rigor_lib.errors import InternalError
from rigor_lib.findings import finding

NAMESPACE = "c-rigor-gate"
KIND_SUPPRESSION = "suppression"
KIND_TEST_REMOVAL = "test-removal"
KIND_RATCHET = "ratchet"
KIND_EQUIVALENT_MUTANT = "equivalent-mutant"
KINDS = (KIND_SUPPRESSION, KIND_TEST_REMOVAL, KIND_RATCHET, KIND_EQUIVALENT_MUTANT)

# --- BEGIN witness-equivalent-mutant (P002 Q3, owner decision 4: NOT YET CONFIRMED) ---------------
# An equivalent mutant of the gate-held witness (gate `mutants-witness`), kept apart from
# `equivalent-mutant` so that an approval written for the witness can never cover a same-id mutant of
# the implementer's code. If the owner rejects the kind, delete this block; nothing else refers to it.
KIND_WITNESS_EQUIVALENT_MUTANT = "witness-equivalent-mutant"
KINDS = KINDS + (KIND_WITNESS_EQUIVALENT_MUTANT,)
# --- END witness-equivalent-mutant ------------------------------------------------------------------

# --- Human signatures (#270, owner decision 2026-11-29) ---------------------------------------------
# Every kind loosens a check unless it is listed here, so a new kind needs a human until it is listed.
TIGHTENING_KINDS = frozenset()
HUMAN_NAMESPACE = "c-rigor-gate-human"
HUMAN_SIGNATURE_SUFFIX = b".human.sig"
DEFAULT_HUMAN_SIGNERS = os.path.join(os.path.dirname(os.path.dirname(os.path.realpath(__file__))), "human_signers")
REASON_HUMAN_MISSING = "human-signature-missing"
REASON_AGENT_ONLY = "signer-role-insufficient"
REASON_HUMAN_REJECTED = "human-signature-rejected"
_HUMAN_OPTIONS = 'namespaces="%s"' % HUMAN_NAMESPACE
# -----------------------------------------------------------------------------------------------------
_DOCUMENT_KEYS = {"kind", "scope", "reason", "repo_sha"}
_FULL_SHA = re.compile(r"[0-9a-f]{40}")
_SSH_TIMEOUT_SECONDS = 60

# `<sha256 of the json bytes>.json`, its signature `<same>.json.sig` and its human countersignature
# `<same>.json.human.sig`.
APPROVAL_FILE_NAME = re.compile(rb"[0-9a-f]{64}\.json(\.sig|\.human\.sig)?")


@dataclass(frozen=True)
class Approval:
    kind: str
    scope: str
    reason: str
    repo_sha: str
    stem: str  # sha256 of the approval's JSON bytes


class ApprovalSet:
    """Approvals that verified and apply to the graded head, plus problems found."""

    def __init__(self, valid, problems):
        self.valid = valid
        self.problems = problems  # list of forged-approval findings

    def covering(self, kind, scope):
        """The approval for exactly this kind and scope, or None."""
        for approval in self.valid:
            if approval.kind == kind and approval.scope == scope:
                return approval
        return None


EMPTY = ApprovalSet([], [])


def approval_lookalike_findings(tree_paths):
    """Approvals never live in the graded repo: any file of the head's tree (raw paths) named like one is a finding."""
    found = []
    for raw in tree_paths:
        basename = raw.rsplit(b"/", 1)[-1]
        if APPROVAL_FILE_NAME.fullmatch(basename):
            found.append(finding("approval-in-repo", path=paths.display_path(raw)))
    return found


def _ssh_keygen(args, input_bytes=None):
    """Run ssh-keygen; return (returncode, stdout bytes). A missing tool is an internal error."""
    env = {"PATH": os.environ.get("PATH", ""), "LC_ALL": "C"}
    try:
        done = subprocess.run(["ssh-keygen"] + [os.fsencode(a) for a in args], env=env,
                              input=input_bytes if input_bytes is not None else b"",
                              capture_output=True, timeout=_SSH_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as exc:
        raise InternalError("cannot run ssh-keygen: %s" % exc) from exc
    return done.returncode, done.stdout


def _principals_for(signature_path, allowed_signers):
    code, out = _ssh_keygen(["-Y", "find-principals", "-f", allowed_signers, "-s", signature_path])
    if code != 0:
        return []
    return [line for line in out.decode("utf-8", "replace").splitlines() if line.strip()]


def signing_principals(data, signature_path, allowed_signers, namespace=NAMESPACE):
    """Every allowed principal whose key signed exactly `data` in `namespace`."""
    found = []
    for principal in _principals_for(signature_path, allowed_signers):
        code, _ = _ssh_keygen(["-Y", "verify", "-f", allowed_signers, "-I", principal,
                               "-n", namespace, "-s", signature_path], input_bytes=data)
        if code == 0:
            found.append(principal)
    return found


def signature_is_valid(data, signature_path, allowed_signers, namespace=NAMESPACE):
    """True if some allowed principal's key signed exactly `data` in `namespace`."""
    return bool(signing_principals(data, signature_path, allowed_signers, namespace))


def load_roles(path):
    """{principal: set of approval kinds it may sign} from `signer_roles.toml`; InternalError if unusable."""
    try:
        document = tomllib.loads(jsonio.read_bytes(path).decode("utf-8"))
    except (OSError, ValueError) as exc:
        raise InternalError("cannot read signer roles %s: %s" % (path, exc)) from exc
    principals = document.get("principal", {})
    if set(document) - {"principal"} or not isinstance(principals, dict):
        raise InternalError("signer roles: only [principal.<name>] tables are allowed")
    roles = {}
    for name, table in principals.items():
        kinds = table.get("kinds") if isinstance(table, dict) and set(table) == {"kinds"} else None
        if not isinstance(kinds, list) or not all(k in KINDS for k in kinds):
            raise InternalError("signer roles: principal %s needs kinds = [known approval kinds]" % name)
        roles[name] = set(kinds)
    return roles


def needs_human(kind):
    """True if an approval of `kind` loosens a check, so it needs a human countersignature."""
    return kind not in TIGHTENING_KINDS


def load_human_signers(path, allowed_signers):
    """Check the human signers file (allowed_signers format, namespace c-rigor-gate-human only).

    InternalError if it is missing or malformed, or if one of its keys is also in `allowed_signers`:
    a human key must be distinct from every agent identity. A file without principals is valid; then
    no approval that loosens a check counts (fail closed)."""
    try:
        text = jsonio.read_bytes(path).decode("utf-8")
        agent_tokens = set(jsonio.read_bytes(allowed_signers).decode("utf-8").split())
    except (OSError, ValueError) as exc:
        raise InternalError("cannot read human signers %s: %s" % (path, exc)) from exc
    for number, line in enumerate(text.splitlines(), 1):
        fields = line.split()
        if not fields or fields[0].startswith("#"):
            continue
        if len(fields) < 4 or fields[1] != _HUMAN_OPTIONS:
            raise InternalError("human signers line %d: needs <principal> %s <key type> <key>"
                                % (number, _HUMAN_OPTIONS))
        if fields[3] in agent_tokens:
            raise InternalError("human signers line %d: the key of %s is also in allowed_signers"
                                % (number, fields[0]))


def _agent_signed(data, signature_path, allowed_signers):
    """True if a key of `allowed_signers` (an agent identity) made this signature over `data` as a human one."""
    if not _principals_for(signature_path, allowed_signers):
        return False
    code, _ = _ssh_keygen(["-Y", "check-novalidate", "-n", HUMAN_NAMESPACE, "-s", signature_path],
                          input_bytes=data)
    return code == 0


def _human_reason(data, kind, json_path, allowed_signers, human_signers):
    """None if the human countersignature rule holds for this approval, else the problem reason."""
    human_path = json_path + HUMAN_SIGNATURE_SUFFIX
    if not os.path.isfile(human_path):
        return REASON_HUMAN_MISSING if needs_human(kind) else None
    if signing_principals(data, human_path, human_signers, HUMAN_NAMESPACE):
        return None
    if _agent_signed(data, human_path, allowed_signers):
        return REASON_AGENT_ONLY
    return REASON_HUMAN_REJECTED


def _is_nonempty_string(value):
    return isinstance(value, str) and value != ""


def _parse_document(data, stem):
    """Strictly parse approval JSON; None if malformed."""
    try:
        document = jsonio.strict_loads(data)
    except ValueError:
        return None
    if not isinstance(document, dict) or set(document) != _DOCUMENT_KEYS:
        return None
    if document["kind"] not in KINDS:
        return None
    if not _is_nonempty_string(document["scope"]) or not _is_nonempty_string(document["reason"]):
        return None
    sha = document["repo_sha"]
    if not isinstance(sha, str) or not _FULL_SHA.fullmatch(sha):
        return None
    return Approval(document["kind"], document["scope"], document["reason"], sha, stem)


def _forged(file_name, reason):
    return finding("forged-approval", file=paths.display_path(file_name), reason=reason)


def _check_one(directory, stem, allowed_signers, roles=None, human_signers=DEFAULT_HUMAN_SIGNERS):
    """Verify one `<stem>.json`. Returns (Approval or None, problem reason or None).

    With `roles` (from load_roles) the signer's principal must be listed with the approval's kind.
    A kind that loosens a check also needs a countersignature by a key of `human_signers`."""
    json_path = os.path.join(directory, stem + b".json")
    signature_path = json_path + b".sig"
    if not os.path.isfile(json_path) or os.path.islink(json_path):
        return None, "unrecognised-file"
    if not os.path.isfile(signature_path):
        return None, "unsigned"
    data = jsonio.read_bytes(json_path)
    if jsonio.sha256_hex(data).encode("ascii") != stem:
        return None, "name-mismatch"
    principals = signing_principals(data, signature_path, allowed_signers)
    if not principals:
        return None, "signature-rejected"
    approval = _parse_document(data, stem.decode("ascii"))
    if approval is None:
        return None, "malformed"
    if roles is not None and not any(approval.kind in roles.get(p, ()) for p in principals):
        return None, "kind-not-allowed-for-signer"
    reason = _human_reason(data, approval.kind, json_path, allowed_signers, human_signers)
    if reason is not None:
        return None, reason
    return approval, None


def _tighten_reason(approval, since, claims):
    """"tighten-only" if the switch is on and this approval's claim entry came after the switch was turned on."""
    subject = ledger_lib.make_subject(approval.kind, approval.scope, approval.stem)
    seq = claims.get(subject)
    if since is not None and seq is not None and seq > since:
        return "tighten-only"
    return None


def _classify_names(names):
    """Split directory names into approval stems and everything else."""
    stems = set()
    orphans = []
    others = []
    for name in names:
        if not APPROVAL_FILE_NAME.fullmatch(name):
            others.append(name)
        elif name.endswith(b".json"):
            stems.add(name[:-len(b".json")])
    for name in names:
        if name.endswith(b".sig") and APPROVAL_FILE_NAME.fullmatch(name):
            if name[:64] not in stems:
                orphans.append(name)
    return sorted(stems), sorted(orphans), sorted(others)


def load_verified(directory, applies, allowed_signers, roles_path=None, ledger=None,
                  human_signers=DEFAULT_HUMAN_SIGNERS):
    """Verify every file in the approvals directory; `applies(approval)` says whether a verified one applies to the
    graded head (approvals_resolve: its `repo_sha` is an ancestor of the head). Only approvals_resolve calls this.

    `human_signers`: the human signers file (always applied; the gate's own file by default). An
    approval of a kind that loosens a check counts only with a countersignature by one of its keys.
    `roles_path`: a signer_roles.toml; when given, a signer may only sign the kinds listed for it.
    `ledger`: a ledger directory; when its tighten-only switch is on, an approval whose claim entry
    comes after the `tighten-only-on` entry does not count. Without both, nothing changes."""
    raw_directory = os.fsencode(directory)
    if not os.path.isdir(raw_directory):
        raise InternalError("approvals path is not a directory: %s" % directory)
    names = sorted(os.listdir(raw_directory))
    if not names:
        return EMPTY
    if not os.path.isfile(allowed_signers):
        raise InternalError("allowed_signers file not found: %s" % allowed_signers)
    load_human_signers(human_signers, allowed_signers)
    stems, orphans, others = _classify_names(names)
    problems = [_forged(name, "unrecognised-file") for name in others]
    problems += [_forged(name, "orphan-signature") for name in orphans]
    roles = load_roles(roles_path) if roles_path is not None else None
    since = ledger_lib.tighten_only_since(ledger) if ledger is not None else None
    claims = ledger_lib.claim_seqs(ledger) if since is not None else {}
    valid = []
    for stem in stems:
        approval, reason = _check_one(raw_directory, stem, allowed_signers, roles, human_signers)
        if reason is None:
            reason = _tighten_reason(approval, since, claims)
        if reason is not None:
            problems.append(_forged(stem + b".json", reason))
        elif applies(approval):
            valid.append(approval)
    return ApprovalSet(valid, problems)


# --- approvals.resolved.json (#358): written once per grade by approvals_resolve, read by every gate --------------
RESOLVED_FILE = "approvals.resolved.json"
_RESOLVED_KEYS = {"error", "problems", "valid"}
_APPROVAL_KEYS = ("kind", "scope", "reason", "repo_sha", "stem")


def resolved_document(approval_set=None, error=None):
    """The document of an ApprovalSet, or of the InternalError resolving raised (every reader raises it again)."""
    if error is not None:
        return {"error": error, "problems": [], "valid": []}
    return {"error": None, "problems": approval_set.problems,
            "valid": [{key: getattr(a, key) for key in _APPROVAL_KEYS} for a in approval_set.valid]}


def from_resolved(document):
    """The ApprovalSet of a resolved document; its error, if it has one, is raised as an InternalError."""
    if not isinstance(document, dict) or set(document) != _RESOLVED_KEYS:
        raise InternalError("approvals.resolved.json: not a resolved approvals document")
    if document["error"] is not None:
        raise InternalError(document["error"])
    try:
        valid = [Approval(*(item[key] for key in _APPROVAL_KEYS)) for item in document["valid"]]
    except (KeyError, TypeError) as exc:
        raise InternalError("approvals.resolved.json: malformed approval: %s" % exc) from exc
    return ApprovalSet(valid, list(document["problems"]))


def load_resolved(path):
    """The ApprovalSet a grade resolved once (approvals_resolve), read from `approvals.resolved.json`."""
    return from_resolved(jsonio.strict_loads(jsonio.read_bytes(path)))


def create_approval(kind, scope, reason, repo_sha, key_path, out_dir):
    """Write `<sha256>.json` and sign it. Returns the path of the JSON file."""
    if kind not in KINDS:
        raise InternalError("unknown approval kind: %r" % kind)
    if not _is_nonempty_string(scope) or not _is_nonempty_string(reason):
        raise InternalError("scope and reason must be non-empty")
    if not _FULL_SHA.fullmatch(repo_sha):
        raise InternalError("repo-sha must be a full lowercase 40-hex commit id")
    data = jsonio.canonical_dumps({"kind": kind, "scope": scope, "reason": reason,
                                   "repo_sha": repo_sha})
    os.makedirs(out_dir, exist_ok=True)
    json_path = os.path.join(out_dir, jsonio.sha256_hex(data) + ".json")
    jsonio.write_atomic(json_path, data)
    try:
        _sign(json_path, key_path)
    except Exception:
        _remove_quietly(json_path)
        _remove_quietly(json_path + ".sig")
        raise
    return json_path


def countersign(json_path, key_path):
    """Write `<json>.human.sig`, the human countersignature of an approval. Returns its path."""
    name = os.path.basename(os.fsencode(json_path))
    data = jsonio.read_bytes(json_path)
    if not name.endswith(b".json") or not APPROVAL_FILE_NAME.fullmatch(name) \
            or jsonio.sha256_hex(data).encode("ascii") != name[:-len(b".json")]:
        raise InternalError("not an approval file named by its sha256: %s" % json_path)
    code, signature = _ssh_keygen(["-Y", "sign", "-n", HUMAN_NAMESPACE, "-f", key_path], input_bytes=data)
    if code != 0 or not signature:
        raise InternalError("ssh-keygen could not countersign the approval")
    path = os.fsdecode(os.fsencode(json_path) + HUMAN_SIGNATURE_SUFFIX)
    jsonio.write_atomic(path, signature)
    return path


def _sign(json_path, key_path):
    code, _ = _ssh_keygen(["-Y", "sign", "-n", NAMESPACE, "-f", key_path, json_path])
    if code != 0 or not os.path.isfile(json_path + ".sig"):
        raise InternalError("ssh-keygen could not sign the approval")


def _remove_quietly(path):
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass
