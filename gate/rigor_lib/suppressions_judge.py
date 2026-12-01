"""Judge of `suppressions` (#359): the graded head files and the change, from the git facts, against the approvals
`clone` resolved (suppressions.judge)."""

from rigor_lib import approvals, gitfacts_data, product_layout, suppressions
from rigor_lib.judge_io import REQUIRED

GATES = (suppressions.GATE_ID,)
ROLES = {"gitfacts": REQUIRED, "approvals": REQUIRED, "product": REQUIRED}


def judge(manifest):
    facts = gitfacts_data.load(manifest.path("gitfacts"))
    product = product_layout.load_product(manifest.path("product"))
    resolved = approvals.load_resolved(manifest.path("approvals"))
    return suppressions.judge(facts, resolved, gitfacts_data.copied(product, facts.tree))
