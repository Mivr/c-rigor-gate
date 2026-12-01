"""Judge of `layering` (T087, #359): the facts against `products/<p>/architecture.toml`.

A product without the file has no contract: PASS with info `no-architecture`, and the manifest's other roles are null
(a NOT_RUN would fail every product that has none)."""

from rigor_lib import facts_data, facts_policy, facts_third_party, layering, layering_check
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL

GATES = (layering_check.GATE_ID,)
ROLES = {"architecture": OPTIONAL, "facts": OPTIONAL, "policy": OPTIONAL, "third_party": OPTIONAL}
NO_ARCHITECTURE = "no-architecture"


def judge(manifest):
    path = manifest.optional("architecture")
    if path is None:
        return GateResult(layering_check.GATE_ID, [finding(NO_ARCHITECTURE, severity=SEVERITY_INFO)], {})
    arch = layering.load(path)
    facts = facts_data.load_facts_dir(manifest.path("facts"))
    policy = facts_policy.load_policy(manifest.path("policy"))
    return layering_check.run(facts, arch, policy.trusted, facts_third_party.load(manifest.path("third_party")))
