"""Gate `decoupling` of `rigor grade`: the decoupling rules of a product, under its baseline ratchet.

A product adopts the rules with `products/<p>/decoupling.toml` (`decoupling_config`); without it the gate is PASS
with the info `not-applicable`, before anything is read. With it:
  * the head is modelled from the assembled tree (`decoupling_model`: the BUCK files and the `#include` lines) and
    the facts both fact gates already built say whose symbols each target's objects reference;
  * `decoupling_rules` lists every violation and `decoupling_baseline` judges them against
    `products/<p>/decoupling-baseline.toml` (absent: nothing is tolerated): a violation the list does not name is an
    error, and so is an entry that is no longer a violation (`stale-baseline`);
  * `decoupling_iface` compares the frozen headers of the merge base with the head (`interface-changed`); the merge
    base's files are those `clone` read into the git facts (gitfacts.py), never the clone itself.
The info `decoupling-inputs` carries the sha256 of both product files, so the verdict commits to them.
NOT_RUN unless `assemble` and `buckfiles` passed and the facts built. docs/decoupling.md.
"""

import os

from rigor_lib import decoupling_baseline, decoupling_config, decoupling_judge, grade_checks, grade_judge, grade_toolchain
from rigor_lib import grade_context, layering

GATE_ID = decoupling_judge.GATE_ID
INPUTS = decoupling_judge.INPUTS


def _product_file(g, name):
    return os.path.join(os.path.dirname(g.args.product), name)


def load_config(g):
    """The product's Config, or None when it has no `decoupling.toml`."""
    return decoupling_config.load_for_product(g.args.product)


def load_baseline_file(directory):
    """The baseline of the product files in `directory`; without the file nothing is tolerated."""
    path = os.path.join(directory, decoupling_baseline.FILE_NAME)
    return decoupling_baseline.load(path) if os.path.isfile(path) else decoupling_baseline.parse("")


def judge_inputs(g, config_path, facts_directory):
    """The manifest roles of the `decoupling` judge (decoupling_judge) for a product with `decoupling.toml`."""
    product_dir = os.path.dirname(g.args.product)
    architecture = os.path.join(product_dir, layering.FILE_NAME)
    baseline = os.path.join(product_dir, decoupling_baseline.FILE_NAME)
    plan = grade_judge.write_plan(g, GATE_ID, "plan", {"product_paths": g.product_paths})
    return {"config": config_path, "architecture": architecture if os.path.isfile(architecture) else None,
            "baseline": baseline if os.path.isfile(baseline) else None, "tree": grade_context.product_dir(g.tree), "plan": plan,
            "gitfacts": g.gitfacts, "facts": facts_directory}


def decoupling_gate(g):
    path = _product_file(g, decoupling_config.FILE_NAME)
    if not os.path.isfile(path):
        return grade_judge.run(g, decoupling_judge, {role: None for role in decoupling_judge.ROLES})
    load_config(g)   # a defect of the file is exit 2 before anything else, as before the toolchain check

    def judged(grading):
        if any(grading.status.get(gate) != "PASS" for gate in ("assemble", "buckfiles")):
            return None
        built = grade_checks.build_facts(grading)
        if isinstance(built, str):
            return None
        return grade_judge.run(grading, decoupling_judge, judge_inputs(grading, path, built.directory), built.metadata)
    return grade_toolchain.needs_toolchain(GATE_ID, judged)(g)


def apart_tests(g, tests):
    """The `tests` that are integration or simulation tests by the product's declarations: never a module's own
    tests, whatever their package holds (`grade_mutants.own_tests`)."""
    config = load_config(g)
    if config is None:
        return frozenset()
    return frozenset(t for t in tests if config.is_in("integration", t) or config.is_in("simulation", t))
