"""Judge of `mode-divergence` (T023, T138, #359): the release facts against their `san`, `msan` and `tsan` twins
(modes_compare), once every twin exists and built.

The planner's `plan` file: `release` (the release `c_facts` labels, in the order their files are numbered),
`existing` ({mode: the twin labels Buck2 has}), `msan_blocked` (release labels whose module has a sysroot library
beyond libc and pthread in its link closure: no msan twin) and `built` ({"release" or mode: the labels that built,
with their `[calls]`}). `release` is the directory of the release facts and calls; `<mode>` that of the mode's twins;
`release_<mode>` the release side cut to the targets the mode has a twin for (null when it is all of them)."""

from rigor_lib import modes_compare
from rigor_lib.findings import GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATES = (modes_compare.GATE_ID,)
MODES = ("san", "msan", "tsan")
ROLES = dict({"plan": REQUIRED, "release": OPTIONAL},
             **{mode: OPTIONAL for mode in MODES}, **{"release_" + mode: OPTIONAL for mode in MODES})


def twin(label, mode):
    """`//pkg:x_facts` -> `//pkg:x_facts_<mode>`."""
    return "%s_%s" % (label, mode)


def twins_of(release, mode, existing, blocked):
    """(the twins of `mode` the release targets must have, the findings for the ones that do not exist).

    A target with a sysroot library beyond libc and pthread in its closure (`blocked`) has no msan twin
    (`msan-not-applicable` in `tests-msan` names the library for tests): it is left out of the msan comparison."""
    found, twins = [], []
    for label in release:
        if mode == "msan" and label in blocked:
            continue
        if twin(label, mode) in existing:
            twins.append(twin(label, mode))
        else:
            found.append(finding("missing-%s-twin" % mode, target=label))
    return twins, found


def judge(manifest):
    plan = manifest.data("plan")
    release, existing, built = plan["release"], plan["existing"], plan["built"]
    found = []
    for mode in MODES:
        found += [finding("missing-release-twin", target=label, mode=mode) if mode != "san" else
                  finding("missing-release-twin", target=label)
                  for label in existing[mode] if label[:-len("_" + mode)] not in release]
    if not release:
        found.append(finding("no-mode-targets"))
        return GateResult(modes_compare.GATE_ID, found, {})
    twins = {}
    for mode in MODES:
        twins[mode], missing = twins_of(release, mode, set(existing[mode]), set(plan["msan_blocked"]))
        found += missing
    found += [finding("modes-build-failed", target=label, mode="release")
              for label in release if label not in built["release"]]
    for mode in MODES:
        found += [finding("modes-build-failed", target=label, mode=mode)
                  for label in twins[mode] if label not in built.get(mode, [])]
    metadata = {"targets": len(release)}
    if found:
        # Something is missing or did not build: the directories cannot line up, and a comparison
        # of what is left would pass a module it never saw.
        return GateResult(modes_compare.GATE_ID, found, metadata)
    for mode in MODES:
        if not twins[mode]:
            continue
        side = manifest.optional("release_" + mode) or manifest.path("release")
        result = modes_compare.run_dirs(side, manifest.path(mode), mode)
        found += result.findings
        metadata[mode + "_units"] = result.metadata["units"]
    metadata["units"] = metadata.get("san_units", 0)
    return GateResult(modes_compare.GATE_ID, found, metadata)
