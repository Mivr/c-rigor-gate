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
    if "left_to_v1" in run:
        return "left:" + run["left_to_v1"]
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


def limits(name, cpu, wall, slowest_ms, mutants=None):
    """The runs of NAME that hit a limit: CPU of them hit the CPU limit and WALL the backstop, none took longer than
    SLOWEST_MS on the wall clock; and those mutants (MUTANTS of them, default one per run) are crash kills made by a
    run stopped at a limit."""
    report, times = load(name), load(name + ".timing")
    need((times["timeouts_cpu"], times["timeouts_wall"]) == (cpu, wall),
         "%s: expected %d CPU-limit and %d backstop kills: %r" % (name, cpu, wall, times))
    need(times["timeout_wall_ms"] <= slowest_ms * (cpu + wall), "%s: the limit kills took too long: %r" % (name, times))
    hit = [m for m in report["mutants"] if any(kind(r) == "limit" for r in m.get("runs", {}).values())]
    need(len(hit) == (mutants or cpu + wall) and all(m["schema_class"] == "killed-crash" and m["class"] == "killed-crash" for m in hit),
         name + ": the mutants stopped at a limit are not crash kills")
    print("    %s: %d kill(s) at the CPU limit, %d at the wall-clock backstop, %.1f s in all" % (
        name, cpu, wall, times["timeout_wall_ms"] / 1000.0))
    return times


def check_limits():
    # hang: two mutants spin for ever in the test's own process. The CPU limit is 0.5 s (20 x a baseline of a few ms
    # is below the minimum); v1's wall-clock minimum was 5 s. brood: the same spin in a process of another session.
    times = limits("hang_schema", 2, 0, 4000)
    need(400 * 2 <= times["timeout_cpu_ms"] <= 3000 * 2, "hang_schema: not stopped near 0.5 CPU-seconds: %r" % times)
    # hang has two tests and both reach the loop. The default (confirm = "crashes") sends a mutant without a failed
    # check through the v1 path anyway, so after its first limit the schema leaves its other test to that path: two
    # limits for the two hanging mutants. With "survivors" the schema's runs decide and both tests are paid: four.
    first, again = "selftest_scratch_mutsch_m__hang_again_test", "selftest_scratch_mutsch_m__hang_test"
    for m in load("hang_schema")["mutants"]:
        if m["schema_class"] == "killed-crash":
            need([kind(m["runs"][t]) for t in (first, again)] == ["limit", "left:" + first] and "confirm" in m,
                 "hang_schema: a mutant stopped at a limit was run again or not confirmed: %r" % m["runs"])
    need(load("hang_schema")["summary"]["left_to_v1_pairs"] == 2, "hang_schema: expected two runs left to the v1 path")
    limits("hang_schema_survivors", 4, 0, 4000, mutants=2)
    need(load("hang_schema_survivors")["summary"]["left_to_v1_pairs"] == 0, "hang (survivors): a run was left out")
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
    full, alone, survivors = (load(n) for n in ("elig_schema", "elig_schema_alone", "elig_schema_survivors"))
    need(not any("confirm" in m for m in alone["mutants"]) and alone["summary"]["unclassified"] == 10,
         "elig (confirm = none): expected no v1-path run and the 10 mutants outside the schema left without a class")
    # "crashes" and "survivors" differ only for mutants whose schema runs crashed or were stopped at a limit without
    # a failed check: elig has none, so the two reports hold the same mutants; hang has two (the hanging ones).
    need(full["mutants"] == survivors["mutants"] and full["summary"]["confirmed"] == survivors["summary"]["confirmed"],
         "elig: confirm = crashes and confirm = survivors differ without a crash-only mutant")
    crashes, kept = load("hang_schema"), load("hang_schema_survivors")
    need(crashes["summary"]["confirmed"].get("crash-only") == 2 and "crash-only" not in kept["summary"]["confirmed"],
         "hang: the two hanging mutants are confirmed by \"crashes\" and by nothing else: %r / %r"
         % (crashes["summary"]["confirmed"], kept["summary"]["confirmed"]))
    need(all(one(kept, id=m["id"]).get("class") == m["class"] for m in crashes["mutants"]), "hang: a class depends on the confirm mode")
    print("    confirm modes: none leaves the 10 elig mutants outside the schema unclassified; crashes sends the 2 "
          "hanging mutants of hang through the v1 path, survivors does not; the classes are the same")


def main():
    names = sorted(name[:-len(".json")] for name in os.listdir(DIR)
                   if name.endswith("_schema.json") or "_schema_" in name and not name.endswith(".timing.json"))
    need(len(names) >= 20, "expected the report of every schema target, found %d" % len(names))
    for name in names:
        sound(name)
    print("    %d schema reports: no mutant lost, every baseline reproduced in its reach run and in every kill action" % len(names))
    check_limits()
    check_stop_rule()
    check_batches()
    check_confirm_modes()


if __name__ == "__main__":
    main()
