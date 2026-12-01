"""Command line options shared by the gates that accept approvals, and `rigor approvals resolve` (#358)."""

import os

from rigor_lib import approvals, approvals_resolve
from rigor_lib.errors import InternalError
from rigor_lib.runner import EXIT_PASS

DEFAULT_ALLOWED_SIGNERS = os.path.join(
    os.path.dirname(os.path.dirname(os.path.realpath(__file__))), "allowed_signers")


def add_approval_arguments(parser, repo_and_head_optional):
    """Add --approvals, --allowed-signers and --human-signers; optionally also --repo and --head.

    The approval's repo-sha must be an ancestor of the graded head, so a gate with approvals
    needs a repository and head even if the gate itself reads no git data.
    """
    parser.add_argument("--approvals", help="directory of signed approvals (outside the repo)")
    parser.add_argument("--allowed-signers", default=DEFAULT_ALLOWED_SIGNERS,
                        help="allowed_signers file (default: the one shipped in gate/)")
    parser.add_argument("--human-signers", default=approvals.DEFAULT_HUMAN_SIGNERS,
                        help="human signers file for approvals that loosen a check (default: the one shipped in gate/)")
    parser.add_argument("--signer-roles", help="signer_roles.toml: limit each signer to its kinds (off if absent)")
    parser.add_argument("--ledger", help="ledger directory: honour its tighten-only switch (off if absent)")
    if repo_and_head_optional:
        parser.add_argument("--repo", help="graded repository (required with --approvals)")
        parser.add_argument("--head", help="graded head revision (required with --approvals)")


def load_from_args(args):
    """The ApprovalSet for these arguments: the grade's `approvals.resolved.json` when `args.resolved_approvals` names
    it (`rigor grade` resolves once, in `clone`), else verified now for --repo/--head; empty without --approvals."""
    resolved = getattr(args, "resolved_approvals", None)
    if resolved is not None:
        return approvals.load_resolved(resolved)
    return approvals_resolve.from_args(args)


def run_resolve(args):
    head = approvals_resolve.commit(args.repo, args.head)
    document = approvals_resolve.resolve(args.approvals, args.repo, head, args.allowed_signers, args.human_signers,
                                         args.signer_roles, args.ledger)
    approvals_resolve.write(args.resolved_out, document)
    if document["error"] is not None:
        raise InternalError("%s (written to %s)" % (document["error"], args.resolved_out))
    print("approvals: %d valid, %d problems" % (len(document["valid"]), len(document["problems"])))
    return EXIT_PASS


def add_parser(subparsers):
    parser = subparsers.add_parser("approvals", allow_abbrev=False, help="the approvals of a grade")
    commands = parser.add_subparsers(dest="approvals_command", required=True)
    resolve = commands.add_parser("resolve", allow_abbrev=False,
                                  help="verify the approvals once for a graded head: approvals.resolved.json")
    resolve.add_argument("--repo", required=True)
    resolve.add_argument("--head", required=True)
    add_approval_arguments(resolve, repo_and_head_optional=False)
    # Not `dest="out"`: cli.report_internal_error deletes args.out; a document that holds an error is still the result.
    resolve.add_argument("--out", dest="resolved_out", required=True)
    resolve.set_defaults(handler=run_resolve, gate_id=None)
