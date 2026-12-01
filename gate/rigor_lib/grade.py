"""`rigor grade`: grade one product change end to end and write a verdict.

The product repository is cloned; everything after that reads the clone. The grading tree is
built from gate files plus the product files its layout allows. Gates are listed in
grade_pipeline.GATES. See docs/grade.md.
"""

import argparse
import os
import subprocess
import sys
import time

from rigor_lib import approvals, baselines, cells, grade_context, grade_pipeline, grade_policy, jsonio, product_layout, runner, tiers
from rigor_lib import graph_engine, input_snapshot, verdict, verdict_inputs
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding

SIGN_NAMESPACE = "c-rigor-gate-verdict"
# #364: the in-process engine (each gate queries, builds and judges in turn) and the graph engine (graph_engine: the gates
# up to `tests-stub` in stages over one daemon, their judges as cached Buck2 actions). In-process stays the default until
# the graph engine covers every gate and the owner switches it.
ENGINE_INPROCESS, ENGINE_GRAPH = "inprocess", "graph"
SIGN_TIMEOUT_SECONDS = 60


def run_gates(g, steps=None):
    """Run the pipeline. Returns the exception that stopped it, or None. `steps` ({gate id: step}) replaces the steps of
    those gates (the graph engine's, graph_engine.steps)."""
    chosen = getattr(g, "selected", None)
    for gate_id, step in grade_pipeline.GATES:
        if chosen is not None and gate_id not in chosen:
            continue   # `--only`: not part of this grade (nor of its order)
        step = (steps or {}).get(gate_id, step)
        started = time.monotonic()
        try:
            # #35: every gate's result passes through the one baseline step; no gate reads a baseline itself.
            result = baselines.apply(g, step(g))
        except Exception as exc:  # fail closed: record the gate as failed and stop
            # A judge action of the graph engine records the text the in-process judge's exception would give.
            result = GateResult(gate_id, [finding("internal-error")],
                                {"error": getattr(exc, "recorded", None) or "%s: %s" % (type(exc).__name__, exc)})
            write_result(g, result, started)
            print("%-14s FAIL (internal error: %s)" % (gate_id, exc), file=sys.stderr)
            return exc
        if result is None:
            print("%-14s NOT_RUN" % gate_id)
            continue
        write_result(g, result, started)
        g.status[gate_id] = result.status
        print("%-14s %s (%d findings, %.1fs)" % (gate_id, result.status, len(result.findings),
                                                 time.monotonic() - started))
    return None


def write_result(g, result, started):
    result.metadata["seconds"] = round(time.monotonic() - started, 1)
    jsonio.write_atomic(os.path.join(g.results, result.gate + ".json"), result.to_json_bytes())


def sign_verdict(path, key):
    command = ["ssh-keygen", "-Y", "sign", "-n", SIGN_NAMESPACE, "-f", key, path]
    try:
        done = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL,
                              timeout=SIGN_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as exc:
        raise InternalError("cannot run ssh-keygen: %s" % exc) from exc
    if done.returncode != 0 or not os.path.isfile(path + ".sig"):
        raise InternalError("signing failed: %s" % done.stderr.decode("utf-8", "replace").strip())


def discard(path):
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass


def absolute_arguments(args):
    for name in ("product_repo", "task", "product", "approvals", "witness", "perf", "oracle", "sim_salt", "sign_key", "work",
                 "verdict_out"):
        value = getattr(args, name, None)
        if value is not None:
            setattr(args, name, os.path.abspath(value))


def start_grading(args):
    absolute_arguments(args)
    discard(args.verdict_out)  # no stale verdict, and none if we die before writing a new one
    discard(args.verdict_out + ".sig")
    gate_sha, gate_clean = grade_context.gate_checkout_state(args.allow_dirty_gate)
    grade_context.prepare_work(args.work)
    # From here on every subprocess (git, ssh-keygen, Buck2) inherits only the sealed environment.
    grade_context.seal_process_environment(args.work)
    work = args.work
    # Read every input file once. The grade uses the copies; the verdict hashes the same bytes.
    inputs = input_snapshot.snapshot_inputs(args, work)
    order_bytes = jsonio.read_bytes(args.order_file)  # the snapshot; its hash is in `inputs`
    # P002 Q1: a bad bundle is exit 2 here, before `clone`.
    witness, inputs["witness_sha256"] = input_snapshot.snapshot_witness(
        args.witness, os.path.join(work, input_snapshot.INPUTS_DIR, input_snapshot.WITNESS_NAME))
    selected = None
    if getattr(args, "only", None) is not None:   # a partial grade: its order file lists only what runs (and is hashed so)
        if args.sign_key is not None:
            raise InternalError("--only grades are never signed: --sign-key is refused")
        ids = [gate_id for gate_id, _ in grade_pipeline.GATES]
        selected = grade_pipeline.selection(args.only, ids)
        order_bytes = "".join(i + "\n" for i in ids if i in selected).encode("ascii")
        with open(args.order_file, "wb") as handle:
            handle.write(order_bytes)
        inputs["order_sha256"] = jsonio.sha256_hex(order_bytes)
    product = product_layout.load_product(args.product)
    # T2G7: the oracle bundle (the hidden half of the replay) is copied and bound like the witness; `args.oracle` then names the
    # copy, which the `oracle` gate loads again. Only its hash enters the verdict.
    oracle_source = getattr(args, "oracle", None)
    if oracle_source is not None:
        args.oracle = os.path.join(work, input_snapshot.INPUTS_DIR, input_snapshot.ORACLE_NAME)
    inputs["oracle_sha256"] = input_snapshot.snapshot_oracle(oracle_source, getattr(args, "oracle", None),
                                                             product.name)
    perf_source = getattr(args, "perf", None)  # callers that build args by hand may omit it
    listed = []
    if perf_source is not None:  # the snapshot of the policy, like every other reader
        listed = grade_policy.load_modules(os.path.join(os.path.dirname(args.product), "policy.toml"))
    perf, inputs["perf_sha256"] = input_snapshot.snapshot_perf(
        perf_source, os.path.join(work, input_snapshot.INPUTS_DIR, input_snapshot.PERF_NAME), product.name, listed)
    return grade_context.Grading(
        args=args, product=product, gate_sha=gate_sha, work=work,
        src=os.path.join(work, "src"), tree=os.path.join(work, "tree"),
        results=os.path.join(work, "results"), test_results=os.path.join(work, "test-results"),
        inputs=inputs, order_bytes=order_bytes, gate_clean=gate_clean, witness=witness, perf=perf,
        selected=selected, product_cell=getattr(args, "product_cell", cells.DEFAULT))


def file_sha256(path):
    return jsonio.sha256_hex(jsonio.read_bytes(path))


def unused_approvals(g, documents):
    """Verdict-level `unused-approval` info findings (docs/grade.md). Approvals that failed validation
    are reported by their gates already and are not in `valid`. Without a graded head (the clone gate
    did not finish) validity cannot be judged and the list is empty; that grade is a FAIL anyway. The
    approvals are those `clone` resolved for the head (#358)."""
    if g.args.approvals is None or not g.head:
        return []
    return verdict.unused_approval_findings(approvals.load_resolved(g.approvals_resolved).valid, documents)


def write_verdict(g):
    """`rigor verdict` over the results, plus the bound inputs (and `uncached`) in the hashed core."""
    order = verdict.parse_order(g.order_bytes)
    documents = verdict.load_results(g.results, order)
    core = verdict.build_core(order, documents)
    core["uncached"] = bool(g.args.uncached)
    core["unused_approvals"] = unused_approvals(g, documents)
    core["inputs"] = verdict_inputs.build_inputs(input_snapshot.bound(g, documents), documents)
    if core["overall"] == verdict.STATUS_PASS and verdict_inputs.missing_inputs(core["inputs"]):
        raise InternalError("a PASS without every input bound: %s"
                            % verdict_inputs.missing_inputs(core["inputs"]))
    document = verdict.build_verdict(core, g.args.order_file, g.results, order, documents)
    jsonio.write_atomic(g.args.verdict_out, jsonio.canonical_dumps(document))
    for entry in core["gates"]:
        print("  %-14s %s" % (entry["id"], entry["status"]))
    print("verdict: %s%s" % (core["overall"], " (uncached)" if core["uncached"] else ""))
    return runner.EXIT_PASS if core["overall"] == verdict.STATUS_PASS else runner.EXIT_FAIL


def run(args):
    g = start_grading(args)
    trees = (g.tree, os.path.join(g.work, grade_context.WITNESS_TREE))
    try:
        engine = getattr(args, "engine", ENGINE_INPROCESS)   # callers that build args by hand may omit it
        failure = run_gates(g, graph_engine.steps(g) if engine == ENGINE_GRAPH else None)
    finally:
        left = {tree: grade_context.kill_daemon(tree) for tree in trees}
    code = write_verdict(g)
    if failure is not None:
        raise InternalError("grading stopped by an internal error: %s" % (failure,))
    for tree in trees:
        grade_context.require_stopped(tree, left[tree])   # #357: exit 2, the verdict left unsigned
        grade_context.require_unwritten(tree)   # #362: no file of the product's directory was written; else exit 2
    if args.sign_key is not None and not g.gate_clean:
        print("rigor grade: dirty gate: the verdict is left unsigned", file=sys.stderr)
    elif args.sign_key is not None:
        try:
            sign_verdict(args.verdict_out, args.sign_key)
        except InternalError:
            discard(args.verdict_out)
            raise
    return code


def _gate_list(text):
    return text.split(",")


def _cell_name(text):
    try:
        return cells.checked(text)
    except InternalError as error:
        raise argparse.ArgumentTypeError(str(error)) from error


def add_parser(subparsers):
    parser = subparsers.add_parser("grade", allow_abbrev=False,
                                   help="clone, assemble, build and judge one product change")
    parser.add_argument("--product-repo", required=True)
    parser.add_argument("--base", required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--task", required=True, help="TASK.toml (the contract)")
    parser.add_argument("--product", required=True, help="products/<name>/product.toml")
    parser.add_argument("--approvals")
    parser.add_argument("--witness", metavar="DIR",
                        help="witness bundle (docs/witness.md); snapshotted into <work>/inputs/witness "
                             "and bound as witness_sha256 (null without it)")
    parser.add_argument("--perf", metavar="DIR",
                        help="perf bundle (docs/perf.md); snapshotted into <work>/inputs/perf and bound as "
                             "perf_sha256 (null without it); loaded and checked, no gate judges it yet")
    parser.add_argument("--oracle", metavar="DIR",
                        help="oracle bundle (docs/oracle.md): the hidden Rust traces the `oracle` gate replays; snapshotted into "
                             "<work>/inputs/oracle and bound as oracle_sha256 (null without it)")
    parser.add_argument("--sim-salt", metavar="FILE",
                        help="the salt of the simulation seeds (lowercase hex; docs/sim.md): the grader's hidden one. Only "
                             "its sha256 enters the verdict (inputs.sim_salt_id); without it the product's "
                             "sim-salt.public is used, else no salt")
    parser.add_argument("--only", type=_gate_list, metavar="A,B",
                        help="a partial grade: run these gates and what they need (grade_pipeline.selection); the others "
                             "are left out of the order, so the verdict can PASS. Never signed (historical canaries, docs/canaries.md)")
    parser.add_argument("--sign-key")
    parser.add_argument("--work", required=True)
    parser.add_argument("--allow-dirty-gate", action="store_true",
                        help="grade although tracked gate files differ from HEAD; the verdict records "
                             "gate_clean=false, is never signed and never verifies")
    parser.add_argument("--tier", choices=tiers.TIERS, default=tiers.DEFAULT,
                        help="nightly (default): the whole grade; merge: fewer sim seeds and no soak "
                             "(docs/grade.md); bound into the verdict")
    parser.add_argument("--uncached", action="store_true",
                        help="no remote action-cache reads or writes: every action runs on a worker")
    parser.add_argument("--product-cell", type=_cell_name, default=cells.DEFAULT, metavar="NAME",
                        help="the name of the product's Buck2 cell in the grading tree (default %(default)s, #361). No "
                             "result depends on it; selftest/grade.sh grades canaries under several names and compares")
    parser.add_argument("--engine", choices=(ENGINE_INPROCESS, ENGINE_GRAPH), default=ENGINE_INPROCESS,
                        help="inprocess (default) or graph: the gates up to tests-stub as Buck2 stages, their judges cached "
                             "actions (#364, docs/grade.md \"Engines\"); the results are the same")
    # Not `dest="out"`: cli.report_internal_error deletes args.out, but a failed grading must
    # leave the FAIL verdict it wrote.
    parser.add_argument("--out", dest="verdict_out", required=True)
    parser.set_defaults(handler=run, gate_id=None)
