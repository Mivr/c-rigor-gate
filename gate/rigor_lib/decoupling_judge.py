"""Judge of `decoupling` (#359): the decoupling rules of a product under its baseline ratchet (docs/decoupling.md).

The head is modelled from the assembled product files (`tree`, the paths in `plan`) and the facts; the frozen headers of
the merge base come from the git facts. Without `decoupling.toml` the gate is PASS with the info `not-applicable` and
every other role is null. The info `decoupling-inputs` carries the sha256 of both product files."""

import os

from rigor_lib import decoupling_baseline, decoupling_config, decoupling_iface, decoupling_model, decoupling_rules
from rigor_lib import facts_data, gitfacts_data, jsonio, layering
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL

GATE_ID = "decoupling"
GATES = (GATE_ID,)
ROLES = {"config": OPTIONAL, "architecture": OPTIONAL, "baseline": OPTIONAL, "tree": OPTIONAL, "plan": OPTIONAL,
         "gitfacts": OPTIONAL, "facts": OPTIONAL}
INPUTS = "decoupling-inputs"
NOT_APPLICABLE = "not-applicable"


def load_config(config, architecture):
    """The Config of `config` (decoupling.toml), with the product's architecture when it has one."""
    return decoupling_config.load(config, None if architecture is None else layering.load(architecture))


def load_baseline(path):
    """The baseline; without the file nothing is tolerated."""
    return decoupling_baseline.parse("") if path is None else decoupling_baseline.load(path)


def _sha256(path):
    return None if path is None else jsonio.sha256_hex(jsonio.read_bytes(path))


def head_model(tree, product_paths):
    def read(path):
        return jsonio.read_bytes(os.path.join(tree, path))
    return decoupling_model.load(product_paths, read)


def base_model(facts):
    """The model of the merge base's files that the product's layout copies, from the git facts: `clone` read the BUCK
    files and every header of a frozen module. Asking for another file, or facts without the model, is exit 2."""
    frozen = facts.frozen
    if frozen is None:
        raise InternalError("the git facts hold no merge-base model")
    if "error" in frozen:
        raise InternalError(frozen["error"])
    files = frozen["files"]

    def read(path):
        if path not in files:
            raise InternalError("the git facts hold no merge-base bytes of %s" % path)
        return facts.blob(files[path])
    return decoupling_model.load(frozen["paths"], read)


def _interfaces(manifest, config, head):
    """The frozen-interface findings; the base is read only when the product declares something to freeze."""
    if not (config.contract or config.frozen):
        return [], []
    return decoupling_iface.findings(base_model(gitfacts_data.load(manifest.path("gitfacts"))), head, config)


def _fan_out_summary(model):
    counts = decoupling_rules.fan_out(model)
    return {"modules": len(counts), "tests_relinked_max": max((c[1] for c in counts.values()), default=0),
            "tests_relinked_sum": sum(c[1] for c in counts.values()), "per_module": counts}


def judge(manifest):
    path = manifest.optional("config")
    if path is None:
        return GateResult(GATE_ID, [finding(NOT_APPLICABLE, severity=SEVERITY_INFO)], {})
    config = load_config(path, manifest.optional("architecture"))
    facts = facts_data.load_facts_dir(manifest.path("facts"))
    head = head_model(manifest.path("tree"), manifest.data("plan")["product_paths"])
    violations, levels = decoupling_rules.violations(head, config, decoupling_rules.uses_from_facts(head, facts))
    baseline = manifest.optional("baseline")
    found, counts = decoupling_baseline.judge(violations, load_baseline(baseline))
    interface_found, frozen = _interfaces(manifest, config, head)
    found.extend(interface_found)
    found.append(finding(INPUTS, severity=SEVERITY_INFO, config_sha256=_sha256(path), baseline_sha256=_sha256(baseline)))
    return GateResult(GATE_ID, found, {"rules": counts, "tests": levels, "frozen": frozen,
                                       "targets": len(head.targets), "fan_out": _fan_out_summary(head)})
