"""`rigor judge GATE --inputs MANIFEST --out RESULT`: one gate's judge over a manifest of files (judge_io,
docs/judges.md). The judges of part (a) of #359; part (b) adds those of fuzz, sim, oracle, perf, mutants and witness."""

from rigor_lib import applicability_judge, build_judge, buckfiles_judge, contract_judge, decoupling_judge, jsonio, judge_io
from rigor_lib import layering_judge, modes_judge, sanitizer_tests_judge, semantic_judge, structure_judge
from rigor_lib import suppressions_judge, symbols_judge, tests_judge, tests_stub_judge
from rigor_lib.errors import InternalError

JUDGES = (contract_judge, suppressions_judge, buckfiles_judge, semantic_judge, symbols_judge, layering_judge,
          decoupling_judge, build_judge, structure_judge, modes_judge, applicability_judge, tests_judge,
          sanitizer_tests_judge, tests_stub_judge)
BY_GATE = {gate: module for module in JUDGES for gate in module.GATES}


def run(args):
    args.gate_id = args.gate   # an internal error leaves an `internal-error` result for this gate (cli)
    manifest = judge_io.parse_manifest(jsonio.read_bytes(args.inputs), args.root)
    if manifest.gate != args.gate:
        raise InternalError("the manifest is for %r, not %r" % (manifest.gate, args.gate))
    return judge_io.run(BY_GATE[args.gate], args)


def add_parser(subparsers):
    parser = subparsers.add_parser("judge", allow_abbrev=False,
                                   help="judge one gate from a manifest of its input files (docs/judges.md)")
    parser.add_argument("gate", choices=sorted(BY_GATE))
    judge_io.add_arguments(parser)
    parser.set_defaults(handler=run, gate_id=None)
