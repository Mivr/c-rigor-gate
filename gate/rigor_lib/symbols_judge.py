"""Judge of `symbols` (#359): the facts against the policy, the libc (and NDK) export lists and the third-party lists
(facts_symbols), plus the `threads` declaration of every test against its own objects (facts_threads, T138).

The declarations come from the planner's `threads` file: {"declared": {test module: bool}}, or {"error": message}
when Buck2 could not list them; that error is raised only when a test needs its declaration, as it was when the gate
queried Buck2 itself."""

from rigor_lib import facts_data, facts_policy, facts_symbols, facts_third_party, facts_threads
from rigor_lib.errors import InternalError
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATES = (facts_symbols.GATE_ID,)
ROLES = {"facts": REQUIRED, "policy": REQUIRED, "libc": REQUIRED, "libc_android": OPTIONAL, "threads": REQUIRED,
         "third_party": REQUIRED}


def declared(document):
    """{test module: its `threads` declaration} of the planner's file; the error it carries is raised here."""
    if "error" in document:
        raise InternalError(document["error"])
    return document["declared"]


def judge(manifest):
    facts = facts_data.load_facts_dir(manifest.path("facts"))
    policy = facts_policy.load_policy(manifest.path("policy"))
    libc = facts_data.load_symbol_list(manifest.path("libc"))
    android = manifest.optional("libc_android")
    android = None if android is None else facts_data.load_symbol_list(android)
    result = facts_symbols.run(facts, policy, libc, facts_third_party.load(manifest.path("third_party")),
                               libc_android=android)
    if any(item.kind == facts_threads.TEST_KIND for item in facts.values()):   # no test, nothing to declare
        result.findings.extend(facts_threads.findings(facts, declared(manifest.data("threads"))))
    return result
