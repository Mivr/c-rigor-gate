#!/usr/bin/env python3
"""Checks of selftest/mutate_schema.sh on the reports of the T142 fixtures (stdlib only).

    check.py DIR
DIR holds `<target>.json` (the report of every schema target and of `<module>_v1`) and `<target>.timing.json`
for hang_schema, brood_schema and doze_schema. Prints one line per check; exits 1 at the first that fails.
"""

import json
import os
import sys

DIR = sys.argv[1]
A, B, C, FAR = ("selftest_scratch_mutsch_m__second_a_test", "selftest_scratch_mutsch_m__second_b_test",
                "selftest_scratch_mutsch_m__second_c_test", "selftest_scratch_mutsch_m_far__second_far_test")


def load(name):
    with open(os.path.join(DIR, name + ".json"), "rb") as handle:
        return json.loads(handle.read())


def need(ok, text):
    if not ok:
        sys.exit("check.py: " + text)


def one(report, **want):
    """The only mutant of the report with these fields."""
    found = [m for m in report["mutants"] if all(m.get(k) == v for k, v in want.items())]
    need(len(found) == 1, "%s: expected one mutant with %r, found %d" % (report["label"], want, len(found)))
    return found[0]


def kind(run):
    """'pass' | 'assert' | 'limit' | 'other' | 'unreached' | 'skipped:<test>' of one run of a mutant."""
    if "killed_by" in run:
        return "skipped:" + run["killed_by"]
    if run.get("unreached"):
        return "unreached"
    if run["timed_out"]:
        return "limit"
    if run["rc"] == 0:
        return "pass"
    return "assert" if "checks failed; first:" in (run["results"] or "") else "other"


def sound(name):
    """What every report must say: no mutant lost or unclassified, every baseline reproduced, reach stable."""
    s = load(name)["summary"]
    need(all(s["baseline_reproduced"].values()) and s["baseline_reproduced"], name + ": a baseline was not reproduced")
    need(s["action_baselines_differ"] == [] and s["reach_mismatches"] == [], name + ": an action's baseline differs")
    need("missing" not in s["status"], name + ": a mutant v1 would run is in no table")
    need(s["confirm_mode"] == "none" or s["unclassified"] == 0, name + ": a mutant v1 would run has no class")
    return s


def limits(name, cpu, wall, slowest_ms):
    """The runs of NAME that hit a limit: CPU of them hit the CPU limit and WALL the backstop, none took longer than
    SLOWEST_MS on the wall clock; and those mutants are crash kills made by a run stopped at a limit."""
    report, times = load(name), load(name + ".timing")
    need((times["timeouts_cpu"], times["timeouts_wall"]) == (cpu, wall),
         "%s: expected %d CPU-limit and %d backstop kills: %r" % (name, cpu, wall, times))
    need(times["timeout_wall_ms"] <= slowest_ms * (cpu + wall), "%s: the limit kills took too long: %r" % (name, times))
    hit = [m for m in report["mutants"] if any(kind(r) == "limit" for r in m.get("runs", {}).values())]
    need(len(hit) == cpu + wall and all(m["schema_class"] == "killed-crash" and m["class"] == "killed-crash" for m in hit),
         name + ": the mutants stopped at a limit are not crash kills")
    print("    %s: %d kill(s) at the CPU limit, %d at the wall-clock backstop, %.1f s in all" % (
        name, cpu, wall, times["timeout_wall_ms"] / 1000.0))
    return times


def check_limits():
    # hang: two mutants spin for ever in the test's own process. The CPU limit is 0.5 s (20 x a baseline of a few ms
    # is below the minimum); v1's wall-clock minimum was 5 s. brood: the same spin in a process of another session.
    times = limits("hang_schema", 2, 0, 4000)
    need(400 * 2 <= times["timeout_cpu_ms"] <= 3000 * 2, "hang_schema: not stopped near 0.5 CPU-seconds: %r" % times)
    times = limits("brood_schema", 2, 0, 4000)
    need(400 * 2 <= times["timeout_cpu_ms"] <= 3000 * 2, "brood_schema: not stopped near 0.5 CPU-seconds: %r" % times)
    # doze: one mutant sleeps. It uses no CPU of its own, so the backstop ends it: 30 s, not ctest's 4 x 10 s.
    times = limits("doze_schema", 0, 1, 45000)
    need(times["timeout_wall_ms"] >= 29000 and times["timeout_cpu_ms"] < 3500, "doze_schema: not the backstop: %r" % times)
    sleeper = one(load("doze_schema"), operator="integer-literal", original="0u")
    need(kind(next(iter(sleeper["runs"].values()))) == "limit", "doze_schema: the sleeping mutant was not stopped")


def check_stop_rule():
    stop, never, v1 = load("second_schema"), load("second_schema_nostop"), load("second_v1")
    need(stop["tests"] == [A, B, C, FAR] and stop["summary"]["test_groups"] == [[A, B, C], [FAR]],
         "second: the tests are not in v1's order and groups: %r" % stop["summary"]["test_groups"])
    # `x > 10` -> `x >= 10`: passes a, fails a check in b, is not run in c nor (another action) in the far test.
    boundary = one(stop, operator="relational", line=8, replacement=">=")
    need([kind(boundary["runs"][t]) for t in (A, B, C, FAR)] == ["pass", "assert", "skipped:" + B, "skipped:" + B],
         "second: the mutant killed by the second test: %r" % boundary["runs"])
    need(boundary["class"] == "killed-assert" and "confirm" not in boundary, "second: a skipped run was not a kill")
    # ... and without the stop rule the same mutant fails a check in c and in the far test too.
    same = one(never, id=boundary["id"])
    need([kind(same["runs"][t]) for t in (A, B, C, FAR)] == ["pass", "assert", "assert", "assert"],
         "second (no stop): %r" % same["runs"])
    # A mutant only the far test kills: its kill is made by the second group's action.
    late = [m for m in stop["mutants"] if m.get("runs") and kind(m["runs"][FAR]) == "assert"]
    need(len(late) >= 1 and all(kind(m["runs"][A]) == "pass" for m in late), "second: no mutant is killed by the far test")
    # The stop rule only removes runs: every run made is the run made without it, and no class moves.
    made = skipped = 0
    for m in stop["mutants"]:
        other = one(never, id=m["id"])
        need(m.get("class") == other.get("class"), "second: the stop rule changed the class of %s" % m["id"])
        for test, run in m.get("runs", {}).items():
            if "killed_by" in run:
                skipped += 1
                need(kind(other["runs"][run["killed_by"]]) == "assert", "second: %s skipped without a kill" % m["id"])
            else:
                made += 1
                need(run == other["runs"][test], "second: run of %s in %s differs without the stop rule" % (m["id"], test))
    need(skipped == stop["summary"]["skipped_after_kill"] and skipped > 0 and never["summary"]["skipped_after_kill"] == 0,
         "second: the summary does not count the skipped runs")
    # v1 records the same skips for the same mutant (its own stop rule).
    old = one(v1, id=boundary["id"])
    need([kind(old["runs"][t]) for t in (A, B, C, FAR)] == ["pass", "assert", "skipped:" + B, "skipped:" + B],
         "second: v1 records the mutant differently: %r" % old["runs"])
    print("    second: %d runs made, %d skipped after a failed check (none without the stop rule); the mutant of the "
          "second test is recorded as v1 records it" % (made, skipped))


def check_batches():
    # multi: 20 mutants of two sources in batches of 16: two batches, two kill actions.
    s = sound("multi_schema")
    need((s["batches"], s["kill_actions"], s["status"]["eligible"]) == (2, 2, 20), "multi: not two batches: %r" % s)
    # pinned: the same module in batches of 16, 4 and 1000: the mutants of the report do not depend on the cut.
    reports = {name: load(name) for name in ("pinned_schema", "pinned_schema_b4", "pinned_schema_b1000")}
    cuts = {name: r["summary"]["batches"] for name, r in reports.items()}
    need(cuts == {"pinned_schema": 2, "pinned_schema_b4": 7, "pinned_schema_b1000": 1}, "pinned: batches %r" % cuts)
    need(all(r["mutants"] == reports["pinned_schema"]["mutants"] for r in reports.values()),
         "pinned: the report depends on the batch size")
    print("    multi: 20 mutants in 2 batches; pinned: 26 mutants, identical in 2, 7 and 1 batch(es)")


def check_confirm_modes():
    full, alone, survivors, v1 = (load(n) for n in ("elig_schema", "elig_schema_alone", "elig_schema_survivors", "elig_v1"))
    old = {m["id"]: m for m in v1["mutants"]}
    need(not any("confirm" in m for m in alone["mutants"]) and alone["summary"]["unclassified"] == 10,
         "elig (confirm = none): expected no v1-path run and the 10 mutants outside the schema left without a class")
    # Three mutants of elig_wide make `while (b < 3)` count down through INT_MIN: the standalone mutant's loop is
    # folded away by the optimiser and passes, the schema's cannot be folded and is stopped at the CPU limit. The
    # schema runs alone call them killed; only the v1 path (confirm = "crashes") says what v1 says: survived.
    slow = [m for m in full["mutants"] if m.get("schema_class") == "killed-crash"]
    need(len(slow) == 3 and all(m["function"] == "elig_wide" and m["class"] == "survived" and
                                all(r["rc"] == 0 for r in old[m["id"]]["runs"].values()) for m in slow),
         "elig: expected three limit kills of the schema that the v1 path corrects to survived")
    for m in slow:
        need(one(survivors, id=m["id"])["class"] == "killed-crash" and "confirm" not in one(survivors, id=m["id"]),
             "elig (confirm = survivors): a limit kill went through the v1 path")
    need(sum(1 for m in survivors["mutants"] if "confirm" in m) == sum(1 for m in full["mutants"] if "confirm" in m) - 3,
         "elig (confirm = survivors): unexpected set of confirmed mutants")
    print("    elig: 3 mutants are stopped at the CPU limit in the schema and survive in v1; confirm = \"crashes\" "
          "reports them as v1 does, \"survivors\" and \"none\" as crash kills")


def main():
    names = sorted(name[:-len(".json")] for name in os.listdir(DIR)
                   if name.endswith("_schema.json") or "_schema_" in name and not name.endswith(".timing.json"))
    need(len(names) >= 19, "expected the report of every schema target, found %d" % len(names))
    for name in names:
        sound(name)
    print("    %d schema reports: no mutant lost, every baseline reproduced in its reach run and in every kill action" % len(names))
    check_limits()
    check_stop_rule()
    check_batches()
    check_confirm_modes()


if __name__ == "__main__":
    main()
