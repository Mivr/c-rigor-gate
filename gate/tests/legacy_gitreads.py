"""A frozen copy of how the grade read git before #358, for the tests that prove the new readers equal it.

Before #358 every gate read the clone itself: `contract` and `suppressions` diffed it (one `git diff -U0` per path, one
`git cat-file` per file), `buckfiles` and `decoupling` listed trees, the witness gates diffed again, and every reader of
approvals (`suppressions`, each `tests-*`, the mutants gates, the baselines, the unused-approval report) verified the
whole directory again, with git asked about each approval's ancestry. The code below is that code, taken from main at
bc4ac9a with only the names changed. The shared pure helpers it calls (patterns, check_entries, the approval checks of
one file) are the live ones: the readers are what #358 replaced, so they are what is compared.

`both_load_approvals` runs the old verification and the new one (approvals_resolve, through the document and back)
on the same inputs, requires the same ApprovalSet or the same InternalError, and returns the new result: every
existing approval test that calls it is an equivalence test of the old and new resolution.
"""

import os
import tempfile

from rigor_lib import approvals, approvals_resolve, contract, decoupling_model, gitfacts, gitfacts_data, gitrun, grade_tree
from rigor_lib import jsonio, ledger
from rigor_lib import paths, product_layout, suppressions
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding

_PLAIN_FILE_MODES = ("100644", "100755")
_DIFF_FLAGS = ["--no-renames", "--no-ext-diff", "--no-textconv", "--ignore-submodules=none", "--full-index"]


def changed_entries(repo, base, head):
    raw = gitrun.run_git(repo, ["diff", "--raw", "-z"] + _DIFF_FLAGS + [base, head, "--"])
    return sorted(gitrun.parse_raw_diff(raw), key=lambda entry: entry.path)


def patch_for_path(repo, base, head, raw_path):
    return gitrun.run_git(repo, ["diff", "-U0", "--no-color", "--text"] + _DIFF_FLAGS + [base, head, "--", raw_path])


def tree_paths(repo, sha):
    raw = gitrun.run_git(repo, ["ls-tree", "-r", "-z", "--name-only", sha])
    if raw == b"":
        return []
    tokens = raw.split(b"\0")
    if tokens[-1] != b"":
        raise InternalError("ls-tree output does not end with NUL")
    return tokens[:-1]


def resolve_range(repo, base_rev, head_rev):
    head = gitrun.resolve_commit(repo, head_rev)
    return gitrun.merge_base(repo, gitrun.resolve_commit(repo, base_rev), head), head


def lookalike_findings(repo, head):
    found = []
    for raw in tree_paths(repo, head):
        if approvals.APPROVAL_FILE_NAME.fullmatch(raw.rsplit(b"/", 1)[-1]):
            found.append(finding("approval-in-repo", path=paths.display_path(raw)))
    return found


def applies_to(approval, repo, head):
    return gitrun.commit_exists(repo, approval.repo_sha) and gitrun.is_ancestor(repo, approval.repo_sha, head)


def load_approvals(directory, repo, head_sha, allowed_signers, roles_path=None, ledger_dir=None,
                   human_signers=approvals.DEFAULT_HUMAN_SIGNERS):
    raw_directory = os.fsencode(directory)
    if not os.path.isdir(raw_directory):
        raise InternalError("approvals path is not a directory: %s" % directory)
    names = sorted(os.listdir(raw_directory))
    if not names:
        return approvals.EMPTY
    if not os.path.isfile(allowed_signers):
        raise InternalError("allowed_signers file not found: %s" % allowed_signers)
    approvals.load_human_signers(human_signers, allowed_signers)
    stems, orphans, others = approvals._classify_names(names)
    problems = [approvals._forged(name, "unrecognised-file") for name in others]
    problems += [approvals._forged(name, "orphan-signature") for name in orphans]
    roles = approvals.load_roles(roles_path) if roles_path is not None else None
    since = ledger.tighten_only_since(ledger_dir) if ledger_dir is not None else None
    claims = ledger.claim_seqs(ledger_dir) if since is not None else {}
    valid = []
    for stem in stems:
        approval, reason = approvals._check_one(raw_directory, stem, allowed_signers, roles, human_signers)
        if reason is None:
            reason = approvals._tighten_reason(approval, since, claims)
        if reason is not None:
            problems.append(approvals._forged(stem + b".json", reason))
        elif applies_to(approval, repo, head_sha):
            valid.append(approval)
    return approvals.ApprovalSet(valid, problems)


def _outcome(load):
    try:
        loaded = load()
    except InternalError as exc:
        return ("error", str(exc)), None
    return ("set", repr(loaded.valid), repr(loaded.problems)), loaded


def new_load_approvals(directory, repo, head_sha, allowed_signers, roles_path=None, ledger_dir=None,
                       human_signers=approvals.DEFAULT_HUMAN_SIGNERS):
    """#358: resolve once into approvals.resolved.json, then read it back as every gate does."""
    document = approvals_resolve.resolve(directory, repo, head_sha, allowed_signers, human_signers, roles_path,
                                         ledger_dir)
    with tempfile.TemporaryDirectory() as scratch:
        path = os.path.join(scratch, approvals.RESOLVED_FILE)
        approvals_resolve.write(path, document)
        return approvals.load_resolved(path)


def both_load_approvals(directory, repo, head_sha, allowed_signers, roles_path=None, ledger_dir=None,
                        human_signers=approvals.DEFAULT_HUMAN_SIGNERS):
    arguments = (os.fspath(directory), os.fspath(repo), head_sha, os.fspath(allowed_signers),
                 roles_path and os.fspath(roles_path), ledger_dir and os.fspath(ledger_dir), os.fspath(human_signers))
    old, _ = _outcome(lambda: load_approvals(*arguments))
    new, loaded = _outcome(lambda: new_load_approvals(*arguments))
    if old != new:
        raise AssertionError("approvals resolved differently:\n old %r\n new %r" % (old, new))
    if loaded is None:
        raise InternalError(new[1])
    return loaded


def contract_run(contract_path, repo, base, head):
    """`contract.run` before #358."""
    loaded = contract.load_contract(contract_path)
    base, head = resolve_range(repo, base, head)
    entries = changed_entries(repo, base, head)
    found = contract.check_entries(loaded, entries)
    found.extend(lookalike_findings(repo, head))
    metadata = {"contract_id": loaded.contract_id, "merge_base": base, "head": head, "changed_paths": len(entries)}
    return GateResult(contract.GATE_ID, found, metadata)


def _head_text(repo, head, entry):
    if entry.new_mode == "160000":
        return b""
    return gitrun.run_git(repo, ["cat-file", "blob", head.encode("ascii") + b":" + entry.path])


def _entry_findings(repo, base, head, entry, approval_set, used, seen):
    if entry.status == "D":
        return []
    shown = paths.display_path(entry.path)
    text = paths.match_text(entry.path)
    found = []
    if suppressions.patterns.is_binary_artifact_name(text):
        found.append(finding("binary-artifact", path=shown))
    patch = patch_for_path(repo, base, head, entry.path)
    for number, pattern_id in suppressions.patch_violations(text, patch, lambda: _head_text(repo, head, entry)):
        seen.add((shown, number, pattern_id))
        approval = approval_set.covering(approvals.KIND_SUPPRESSION,
                                         suppressions.violation_scope(shown, number, pattern_id))
        if approval is None:
            found.append(finding("forbidden-pattern", path=shown, line=number, pattern=pattern_id))
        else:
            used.add(approval.stem)
    return found


def _tree_findings(repo, entries, seen, approval_set, used):
    found = []
    for entry in entries:
        shown = paths.display_path(entry.path)
        data = gitrun.run_git(repo, ["cat-file", "blob", entry.blob])
        for number, pattern_id in suppressions.text_violations(paths.match_text(entry.path), data):
            if (shown, number, pattern_id) in seen:
                continue
            approval = approval_set.covering(approvals.KIND_SUPPRESSION,
                                             suppressions.violation_scope(shown, number, pattern_id))
            if approval is None:
                found.append(finding("forbidden-pattern-in-tree", path=shown, line=number, pattern=pattern_id))
            else:
                used.add(approval.stem)
    return found


def suppressions_run(repo, base, head, approval_set, tree_entries=()):
    """`suppressions.run` before #358, with the approvals already loaded."""
    base, head = resolve_range(repo, base, head)
    used, seen = set(), set()
    found = list(approval_set.problems)
    for entry in changed_entries(repo, base, head):
        found.extend(_entry_findings(repo, base, head, entry, approval_set, used, seen))
    found.extend(_tree_findings(repo, tree_entries, seen, approval_set, used))
    found.extend(lookalike_findings(repo, head))
    return GateResult(suppressions.GATE_ID, found, {"merge_base": base, "head": head, "approvals_used": sorted(used)})


def graded_entries(repo, head, product):
    """`grade_steps._graded_entries` before #358."""
    graded = []
    for entry in grade_tree.list_tree(repo, head):
        try:
            text = entry.path.decode("utf-8")
        except UnicodeDecodeError:
            continue
        if paths.unsafe_path_reason(text) is not None:
            continue
        if product_layout.classify(product, text) != product_layout.COPY:
            continue
        if entry.mode in _PLAIN_FILE_MODES:
            graded.append(entry)
    return graded


def layout_entries(repo, head):
    """What `grade_checks.layout_findings` listed before #358."""
    return [(paths.match_text(e.path), e.mode) for e in grade_tree.list_tree(repo, head)]


def changed_paths(repo, base, head):
    """`grade_witness._changed_paths` before #358."""
    found = []
    for entry in changed_entries(repo, gitrun.merge_base(repo, base, head), head):
        try:
            found.append(entry.path.decode("utf-8"))
        except UnicodeDecodeError:
            continue
    return sorted(set(found))


def commit_model(repo, commit, product):
    """`grade_decoupling.commit_model` before #358."""
    entries = {}
    for entry in grade_tree.list_tree(repo, commit):
        try:
            text = entry.path.decode("utf-8")
        except UnicodeDecodeError:
            continue
        if (paths.unsafe_path_reason(text) is None and entry.mode in _PLAIN_FILE_MODES
                and product_layout.classify(product, text) == product_layout.COPY):
            entries[text] = entry
    return decoupling_model.load(entries, lambda path: gitrun.run_git(repo, ["cat-file", "blob", entries[path].blob]))


def result_bytes(result):
    return jsonio.canonical_dumps({"findings": result.findings, "metadata": result.metadata, "status": result.status})


def resolved_file(scratch, approvals_dir=None, repo=None, head=None, allowed_signers=None, human_signers=None):
    """`approvals.resolved.json` as `clone` writes it (#358), in a new directory under `scratch`; with approvals, the
    resolution is first checked against the old verification. Returns its path, for a test's grading."""
    path = os.path.join(tempfile.mkdtemp(dir=os.fspath(scratch)), approvals.RESOLVED_FILE)
    arguments = (approvals_dir and os.fspath(approvals_dir), repo and os.fspath(repo), head,
                 allowed_signers and os.fspath(allowed_signers),
                 os.fspath(human_signers or approvals.DEFAULT_HUMAN_SIGNERS))
    if approvals_dir is not None:
        old, _ = _outcome(lambda: load_approvals(*arguments[:4], human_signers=arguments[4]))
        new, _ = _outcome(lambda: new_load_approvals(*arguments[:4], human_signers=arguments[4]))
        if old != new:
            raise AssertionError("approvals resolved differently:\n old %r\n new %r" % (old, new))
    approvals_resolve.write(path, approvals_resolve.resolve(*arguments))
    return path


def facts_dir(scratch, repo, base, head, product=None, frozen=None):
    """The git facts `clone` writes (#358) for `base..head` of `repo`, in a new directory under `scratch`."""
    directory = os.path.join(tempfile.mkdtemp(dir=os.fspath(scratch)), "gitfacts")
    gitfacts_data.write(directory, gitfacts.read(os.fspath(repo), base, head, product, frozen))
    return directory
