"""Judge of `perf` (#359, T090, G30): the cost counts of every `c_perf` target the policy declares a complexity class
for, from the records `perf_gate` built and copied (docs/judges.md).

Roles: `task` (role test-author: not applicable), `policy` (`products/<p>/policy.toml`), `perf` (the snapshot of the
`--perf` bundle, or null), `plan` ({"outputs": {target label: the name of its copied `perf.jsonl` under `results`, or
null when it did not build}}) and `results`. What is judged is gate-owned: the targets, their drivers and their
classes come from the policy and the bundle (`perf_policy`), never from the product. Findings:

    perf-class-exceeded       a counter at n2 is above what the class allows (target, class, counter, n1, n2; the counts and the ratio are metadata)
    perf-counter-unavailable  the counter could not be read on the worker: no verdict without counts, so an error
    perf-record-bad           a record whose status is not ok (gen-overflow, run-error, crash, timeout), or too few
    perf-build-failed         the target did not build

A product without perf entries passes with info `no-perf-targets`.
"""

import os

from rigor_lib import jsonio, perf_bundle, perf_judge, perf_policy, role_judge
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATE_ID = "perf"
GATES = (GATE_ID,)
ROLES = {"task": REQUIRED, "policy": REQUIRED, "perf": OPTIONAL, "plan": OPTIONAL, "results": OPTIONAL}


def judge_target(label, module, cost_class, records):
    """The findings of one target, from its parsed records. A finding names what is wrong, never the counts: they can
    differ by a few instructions from one worker to the next, so they go to the metadata (`evidence`)."""
    first, last, why = perf_judge.usable(records)
    where = {"module": module, "target": label, "class": cost_class}
    if why == "record":
        return [finding("perf-record-bad", status=perf_judge.status_of(records), records=len(records), **where)]
    if why == "unavailable":
        return [finding("perf-counter-unavailable", counter=first.get("counter"), errno=first.get("errno"), **where)]
    return [finding("perf-class-exceeded", **dict(where, counter=item["counter"], n1=item["n1"], n2=item["n2"]))
            for item in perf_judge.exceeded(cost_class, records)]


def evidence(cost_class, records):
    """[{counter, n1, n2, count1, count2, ratio, limit}] of a target that left its class (metadata only)."""
    _, _, why = perf_judge.usable(records)
    return perf_judge.exceeded(cost_class, records) if why is None else []


def _summary(records):
    return [{key: record.get(key) for key in ("n", "status", "instructions", "libc_bytes")} for record in records]


def targets_of(policy, bundle_path):
    """The perf targets of the policy, with the bundle's drivers (perf_policy.load)."""
    return perf_policy.load(policy, perf_bundle.load(bundle_path) if bundle_path is not None else None)


def judge(manifest):
    targets = targets_of(manifest.path("policy"), manifest.optional("perf"))
    if not targets:
        return GateResult(GATE_ID, [finding("no-perf-targets", SEVERITY_INFO)], {"targets": {}})
    answer = role_judge.not_applicable(manifest, {"targets": {}})
    if answer is not None:
        return answer
    outputs = manifest.data("plan")["outputs"]
    by_label = {t.label: t for t in targets}
    found, metadata = [], {"targets": {}}
    for label in sorted(by_label):
        module, cost_class = by_label[label].module, by_label[label].cost_class
        name = outputs.get(label)
        if name is None:
            found.append(finding("perf-build-failed", module=module, target=label, **{"class": cost_class}))
            continue
        records = perf_judge.parse_records(label, jsonio.read_bytes(os.path.join(manifest.path("results"), name)))
        metadata["targets"][label] = {"class": cost_class, "records": _summary(records),
                                      "exceeded": evidence(cost_class, records), "cpu": records[0].get("cpu")}
        found.extend(judge_target(label, module, cost_class, records))
    return GateResult(GATE_ID, found, metadata)
