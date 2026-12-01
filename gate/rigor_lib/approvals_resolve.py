"""Verify the approvals of a grade once and write `approvals.resolved.json` (#358; `rigor approvals resolve`).

Verification is approvals.load_verified, unchanged: the name, both signatures (`allowed_signers`, `human_signers`),
symlink refusal, the strict document, signer roles and the ledger's tighten-only switch. What it needs from git, that an
approval's `repo_sha` is an ancestor of the graded head, is asked here, through gitrun's hardened environment (no
replace objects, no grafts). The gates read the result (approvals.load_resolved) and never a signature or the history.

An InternalError while resolving (no such directory, an unusable signers file, ssh-keygen missing) is written into the
document instead of stopping the grade here: every reader raises it again, at the moment the gate that first read the
approvals used to raise it, so the grade fails closed in the same gate with the same message.
"""

import os

from rigor_lib import approvals, gitrun, jsonio
from rigor_lib.errors import InternalError


def commit(repo, rev):
    """The full commit id of `rev` in `repo`."""
    return gitrun.resolve_commit(repo, rev)


def _applies_to(approval, repo, head_sha):
    """An approval is usable only if its repo_sha is an ancestor of the graded head."""
    return (gitrun.commit_exists(repo, approval.repo_sha)
            and gitrun.is_ancestor(repo, approval.repo_sha, head_sha))


def load_approvals(directory, repo, head_sha, allowed_signers, roles_path=None, ledger=None,
                   human_signers=approvals.DEFAULT_HUMAN_SIGNERS):
    """The ApprovalSet of the approvals directory for the graded head `head_sha` (a full commit id) of `repo`."""
    return approvals.load_verified(directory, lambda approval: _applies_to(approval, repo, head_sha), allowed_signers,
                                   roles_path, ledger, human_signers)


def resolve(directory, repo, head_sha, allowed_signers, human_signers, roles_path=None, ledger=None):
    """The resolved document: EMPTY without a directory, else the verified set, or the InternalError it raised."""
    if directory is None:
        return approvals.resolved_document(approvals.EMPTY)
    try:
        loaded = load_approvals(directory, repo, head_sha, allowed_signers, roles_path, ledger,
                                human_signers or approvals.DEFAULT_HUMAN_SIGNERS)
    except InternalError as exc:
        return approvals.resolved_document(error=str(exc))
    return approvals.resolved_document(loaded)


def write(path, document):
    """Write the document read-only: nothing in a grade writes it again (prepare_work clears it before the next)."""
    jsonio.write_atomic(path, jsonio.canonical_dumps(document))
    os.chmod(path, 0o444)


def from_args(args):
    """The ApprovalSet for a gate's own command line (--approvals, --repo, --head, the signers files)."""
    if args.approvals is None:
        return approvals.EMPTY
    if args.repo is None or args.head is None:
        raise InternalError("--approvals needs --repo and --head")
    head = commit(args.repo, args.head)
    return load_approvals(args.approvals, args.repo, head, args.allowed_signers,
                          getattr(args, "signer_roles", None), getattr(args, "ledger", None),
                          getattr(args, "human_signers", None) or approvals.DEFAULT_HUMAN_SIGNERS)
