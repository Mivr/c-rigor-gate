"""`rigor approve`: create a signed approval file (run by the owner or orchestrator).
`rigor countersign`: add the human countersignature to one (run by the owner, #270)."""

from rigor_lib import approvals


def run(args):
    path = approvals.create_approval(args.kind, args.scope, args.reason, args.repo_sha,
                                     args.key, args.out_dir)
    print(path)
    return 0


def run_countersign(args):
    print(approvals.countersign(args.approval, args.key))
    return 0


def add_parser(subparsers):
    parser = subparsers.add_parser("approve", allow_abbrev=False,
                                   help="write and sign an approval file")
    parser.add_argument("--kind", required=True)
    parser.add_argument("--scope", required=True)
    parser.add_argument("--reason", required=True)
    parser.add_argument("--repo-sha", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--out", dest="out_dir", required=True)
    parser.set_defaults(handler=run, gate_id=None)
    counter = subparsers.add_parser("countersign", allow_abbrev=False,
                                    help="write <approval>.human.sig with a human key (namespace %s)"
                                    % approvals.HUMAN_NAMESPACE)
    counter.add_argument("--approval", required=True, help="the <sha256>.json approval file")
    counter.add_argument("--key", required=True, help="private key of a principal in gate/human_signers")
    counter.set_defaults(handler=run_countersign, gate_id=None)
