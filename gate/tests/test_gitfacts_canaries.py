"""#358 over every canary: what `clone` reads into the git facts and the resolved approvals gives every gate exactly what
it read from git before (tests/legacy_gitreads.py, the code of main before #358).

Each canary's product repository is built as the pack builds it (canaries/runner.py), cloned as `rigor grade` clones
it, and `clone` (grade_steps.clone_gate) runs on it. Then, per canary, these must be byte-identical between the old
reads of the clone and the new reads of the facts: the `contract` and `suppressions` results, the head's tree listing of
the layout coverage, the changed paths of the witness scope, the approvals, and for a product with frozen interfaces
the merge-base model and its `interface-changed` findings.
"""

import concurrent.futures
import importlib.util
import os
from types import SimpleNamespace

from rigor_lib import approval_args, approvals, contract, decoupling_iface, decoupling_judge, gitfacts_data, grade_decoupling
from rigor_lib import grade_steps, grade_witness, paths, product_layout
from rigor_lib.errors import InternalError
from tests import legacy_gitreads
from tests.helpers import GATE_DIR, TempDirTestCase

RUNNER = GATE_DIR.parent / "canaries" / "runner.py"
JOBS = 8


def load_runner():
    spec = importlib.util.spec_from_file_location("canary_runner", RUNNER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build(runner, canary_id, work):
    """(repo, base, head, task) of a canary, as the pack grades it."""
    if runner.is_hist(canary_id):
        repo, base, head, _control, pin = runner.build_hist_repo(canary_id, work)
        return repo, base, head, runner.hist_task(canary_id, work, pin)
    repo, base, head = runner.build_repo(canary_id, work)
    return repo, base, head, os.path.join(runner.CANARIES, canary_id, "task.toml")


def grading(runner, canary_id, work, repo, base, head):
    source = os.path.join(runner.CANARIES, canary_id)
    args = SimpleNamespace(product_repo=repo, base=base, head=head, approvals=runner.approvals_dir(canary_id),
                           allowed_signers=approval_args.DEFAULT_ALLOWED_SIGNERS, human_signers=None,
                           product=os.path.join(source, "product.toml"))
    return SimpleNamespace(args=args, work=work, src=os.path.join(work, "src"),
                           product=product_layout.load_product(args.product),
                           gitfacts=os.path.join(work, "gitfacts"),
                           approvals_resolved=os.path.join(work, approvals.RESOLVED_FILE))


def _bytes(result):
    return legacy_gitreads.result_bytes(result)


def _approvals(g):
    if g.args.approvals is None:
        return approvals.EMPTY
    return legacy_gitreads.both_load_approvals(g.args.approvals, g.src, g.head, g.args.allowed_signers,
                                               human_signers=approvals.DEFAULT_HUMAN_SIGNERS)


def _frozen(g, facts):
    """(old, new) of the merge-base model: its targets, paths and frozen headers, and the interface findings."""
    config = grade_decoupling.load_config(g)
    if config is None or not (config.contract or config.frozen):
        return None, facts.frozen
    old = legacy_gitreads.commit_model(g.src, facts.merge_base, g.product)
    head = legacy_gitreads.commit_model(g.src, g.head, g.product)
    new = decoupling_judge.base_model(facts)

    def view(model):
        headers = {label: {path: model.text(path) for path in decoupling_iface.frozen_headers(model, label)}
                   for label in decoupling_iface.frozen_modules(model, config)}
        return (repr(sorted(model.targets.items())), sorted(model.paths), headers,
                decoupling_iface.findings(model, head, config))
    return view(old), view(new)


def legacy_clone(g):
    """`clone_gate` before #358, after the clone: the error it stopped the grade with, or None."""
    try:
        base = legacy_gitreads.gitrun.resolve_commit(g.src, g.args.base)
        head = legacy_gitreads.gitrun.resolve_commit(g.src, g.args.head)
        legacy_gitreads.gitrun.merge_base(g.src, base, head)
    except InternalError as exc:
        return str(exc)
    return None


def compare(g, task):
    """[(what, old, new)] of every read that differs; empty when the facts give exactly what git gave."""
    try:
        grade_steps.clone_gate(g)
    except InternalError as exc:   # `bad-ref`: the grade stops in `clone`, before and after
        return [("clone", legacy_clone(g), str(exc))] if legacy_clone(g) != str(exc) else []
    facts = gitfacts_data.load(g.gitfacts)
    approval_set = _approvals(g)
    resolved = approvals.load_resolved(g.approvals_resolved)
    graded = legacy_gitreads.graded_entries(g.src, g.head, g.product)
    pairs = [
        ("clone", legacy_clone(g), None),
        ("contract", _bytes(legacy_gitreads.contract_run(task, g.src, g.base, g.head)),
         _bytes(contract.judge(contract.load_contract(task), facts))),
        ("suppressions", _bytes(legacy_gitreads.suppressions_run(g.src, g.base, g.head, approval_set, graded)),
         _bytes(grade_steps.suppressions_gate(g))),
        ("graded", [(e.mode, e.blob, e.path) for e in graded],
         [(e.mode, e.blob, e.path) for e in gitfacts_data.copied(g.product, facts.tree)]),
        ("layout", legacy_gitreads.layout_entries(g.src, g.head),
         [(paths.match_text(e.path), e.mode) for e in facts.tree]),
        ("witness", legacy_gitreads.changed_paths(g.src, g.base, g.head), grade_witness._changed_paths(g)),
        ("approvals", (repr(approval_set.valid), repr(approval_set.problems)),
         (repr(resolved.valid), repr(resolved.problems))),
        ("frozen", *_frozen(g, facts)),
    ]
    return [(what, old, new) for what, old, new in pairs if old != new]


def one_canary(runner, canary_id, scratch):
    """(id, differences, what was compared); differences None when the canary could not be built."""
    work = os.path.join(scratch, canary_id)
    os.makedirs(work)
    repo, base, head, task = build(runner, canary_id, work)
    g = grading(runner, canary_id, work, repo, base, head)
    differences = compare(g, task)
    seen = {"facts": os.path.isfile(os.path.join(g.gitfacts, gitfacts_data.FILE_NAME)),
            "frozen": isinstance(gitfacts_data.load(g.gitfacts).frozen, dict) if os.path.isdir(g.gitfacts) else False,
            "approvals": g.args.approvals is not None}
    return canary_id, differences, seen


class EveryCanary(TempDirTestCase):
    def test_the_git_facts_give_every_canary_what_git_gave(self):
        runner = load_runner()
        ids = runner.list_ids()
        self.assertGreater(len(ids), 150)
        with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
            outcomes = list(pool.map(lambda i: one_canary(runner, i, str(self.tmp)), ids))
        for canary_id, differences, _ in outcomes:
            with self.subTest(canary=canary_id):
                self.assertEqual(differences, [], repr(differences)[:3000])
        seen = {key: sorted(i for i, _, s in outcomes if s[key]) for key in ("facts", "frozen", "approvals")}
        self.assertEqual(len(seen["facts"]), len(ids) - 1)   # all but `bad-ref`, whose head does not resolve
        self.assertGreaterEqual(len(seen["frozen"]), 5)
        self.assertIn("decoupling-interface-changed", seen["frozen"])
        self.assertIn("baseline-two-versions", seen["approvals"])
        self.assertLessEqual({"git-graft", "git-replace", "ancestor-suppression", "approval-in-repo"},
                             set(seen["facts"]))


if __name__ == "__main__":
    import unittest
    unittest.main()
