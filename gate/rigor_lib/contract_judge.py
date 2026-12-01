"""Judge of `contract` (#359): the task contract against the git facts of the change (contract.judge)."""

from rigor_lib import contract, gitfacts_data
from rigor_lib.judge_io import REQUIRED

GATES = (contract.GATE_ID,)
ROLES = {"task": REQUIRED, "gitfacts": REQUIRED}


def judge(manifest):
    return contract.judge(contract.load_contract(manifest.path("task")), gitfacts_data.load(manifest.path("gitfacts")))
