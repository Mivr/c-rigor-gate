"""Judge of `semantic-suppressions` (#359): the release facts against the policy (facts_semantic)."""

from rigor_lib import facts_data, facts_policy, facts_semantic, facts_third_party
from rigor_lib.judge_io import REQUIRED

GATES = (facts_semantic.GATE_ID,)
ROLES = {"facts": REQUIRED, "policy": REQUIRED, "third_party": REQUIRED}


def judge(manifest):
    facts = facts_data.load_facts_dir(manifest.path("facts"))
    policy = facts_policy.load_policy(manifest.path("policy"))
    return facts_semantic.run(facts, policy, facts_third_party.load(manifest.path("third_party")))
