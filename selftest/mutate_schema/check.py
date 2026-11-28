#!/usr/bin/env python3
"""Checks of selftest/mutate_schema.sh on the reports of the T142 fixtures (stdlib only).

    check.py DIR
DIR holds `<target>.json` (the report of every schema target and of `<module>_v1`) and `<target>.timing.json`
for hang_schema, brood_schema and doze_schema. Prints one line per check; exits 1 at the first that fails.
"""

import importlib.util
import json
import os
import sys

DIR = sys.argv[1]
_SPEC = importlib.util.spec_from_file_location(
    "schema_compare", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "mutate", "schema",
                                   "schema_compare.py"))
compare = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(compare)
DECISION = "owner decision 2026-11-28"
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
    if "limit_by" in run:
        return "limit:" + run["limit_by"]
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
    # T143: with standalone = "all" every mutant is compiled standalone; one that v1 calls equivalent cannot fail a
    # check, so a schema run that killed one is a defect of the schema or of the equivalence test.
    need(s["standalone_mode"] != "all" or s["equivalent_killed"] == [],
         name + ": mutants v1 calls equivalent were killed by the schema: %r" % s["equivalent_killed"])
    need(s["standalone_mode"] != "all" or s["classed_without_standalone"] == 0, name + ": a mutant was not compiled")
    need(s["confirm_mode"] == "none" or s["classed_without_standalone"] == s["killed_without_standalone"],
         name + ": a mutant the schema did not kill has a class without a standalone compile")
    return s


def limits(name, cpu, wall, slowest_ms, mutants=None, schema_class="killed-limit", final="killed-limit"):
    """The runs of NAME that hit a limit: CPU of them hit the CPU limit and WALL the backstop, none took longer than
    SLOWEST_MS on the wall clock; and those mutants (MUTANTS of them, default one per run) have the class
    SCHEMA_CLASS by their schema runs and FINAL in the end (`killed-limit` under the default `confirm = "limit-final"`,
    `killed-crash` otherwise)."""
    report, times = load(name), load(name + ".timing")
    need((times["timeouts_cpu"], times["timeouts_wall"]) == (cpu, wall),
         "%s: expected %d CPU-limit and %d backstop kills: %r" % (name, cpu, wall, times))
    need(times["timeout_wall_ms"] <= slowest_ms * (cpu + wall), "%s: the limit kills took too long: %r" % (name, times))
    hit = [m for m in report["mutants"] if any(kind(r) == "limit" for r in m.get("runs", {}).values())]
    need(len(hit) == (mutants or cpu + wall) and all(m["schema_class"] == schema_class and m["class"] == final for m in hit),
         "%s: the mutants stopped at a limit are not %s / %s" % (name, schema_class, final))
    print("    %s: %d kill(s) at the CPU limit, %d at the wall-clock backstop, %.1f s in all" % (
        name, cpu, wall, times["timeout_wall_ms"] / 1000.0))
    return times


def check_limits():
    # hang: two mutants spin for ever in the test's own process. The CPU limit is 0.5 s (20 x a baseline of a few ms
    # is below the minimum); v1's wall-clock minimum was 5 s. brood: the same spin in a process of another session.
    times = limits("hang_schema", 2, 0, 4000)
    need(400 * 2 <= times["timeout_cpu_ms"] <= 3000 * 2, "hang_schema: not stopped near 0.5 CPU-seconds: %r" % times)
    # hang has two tests and both reach the loop. The default (T143, confirm = "limit-final"): a limit stop is final,
    # so each hanging mutant costs one limit, its second test is not run and it never goes through the v1 path; it is
    # `killed-limit`. With "crashes" (T142) the mutant goes through the v1 path anyway, so after its first limit the
    # schema leaves its other test to that path: also two limits. With "survivors" the schema's runs decide and both
    # tests are paid: four.
    first, again = "selftest_scratch_mutsch_m__hang_again_test", "selftest_scratch_mutsch_m__hang_test"
    for m in load("hang_schema")["mutants"]:
        if m["schema_class"] == "killed-limit":
            need([kind(m["runs"][t]) for t in (first, again)] == ["limit", "limit:" + first] and "confirm" not in m,
                 "hang_schema: a mutant stopped at a limit was run again or went through the v1 path: %r" % m)
    s = load("hang_schema")["summary"]
    need((s["skipped_after_limit"], s["left_to_v1_pairs"], s["killed_limit"] and len(s["killed_limit"])) == (2, 0, 2),
         "hang_schema: expected two runs left out after a limit and two killed-limit mutants: %r" % s)
    limits("hang_schema_crashes", 2, 0, 4000, schema_class="killed-crash", final="killed-crash")
    for m in load("hang_schema_crashes")["mutants"]:
        if m["schema_class"] == "killed-crash":
            need([kind(m["runs"][t]) for t in (first, again)] == ["limit", "left:" + first] and "confirm" in m,
                 "hang_schema_crashes: a mutant stopped at a limit was run again or not confirmed: %r" % m["runs"])
    need(load("hang_schema_crashes")["summary"]["left_to_v1_pairs"] == 2, "hang (crashes): expected two runs left to v1")
    limits("hang_schema_survivors", 4, 0, 4000, mutants=2, schema_class="killed-crash", final="killed-crash")
    need(load("hang_schema_survivors")["summary"]["left_to_v1_pairs"] == 0, "hang (survivors): a run was left out")
    print("    hang: one limit per hanging mutant, its second test not run, no v1-path run: killed-limit (limit-final)")
    times = limits("brood_schema", 2, 0, 4000)
    need(400 * 2 <= times["timeout_cpu_ms"] <= 3000 * 2, "brood_schema: not stopped near 0.5 CPU-seconds: %r" % times)
    # doze: one mutant sleeps. It uses no CPU of its own, so the backstop ends it: 5 s (T143: clamp(20 x the
    # baseline's wall time, 5 s, 180 s)), not ctest's 4 x 10 s.
    times = limits("doze_schema", 0, 1, 15000)
    need(times["timeout_wall_ms"] >= 5000 and times["timeout_cpu_ms"] < 3500, "doze_schema: not the backstop: %r" % times)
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
    # multi: the mutants of two sources (T143: every listed one is in the schema) in batches of 16: two batches.
    s = sound("multi_schema")
    need((s["batches"], s["kill_actions"], s["status"]["eligible"]) == (2, 2, s["mutants"]), "multi: not two batches: %r" % s)
    # pinned: the same module in batches of 16, 4 and 1000: the mutants of the report do not depend on the cut.
    reports = {name: load(name) for name in ("pinned_schema", "pinned_schema_b4", "pinned_schema_b1000")}
    cuts = {name: r["summary"]["batches"] for name, r in reports.items()}
    need(cuts == {"pinned_schema": 3, "pinned_schema_b4": 10, "pinned_schema_b1000": 1}, "pinned: batches %r" % cuts)
    need(all(r["mutants"] == reports["pinned_schema"]["mutants"] for r in reports.values()),
         "pinned: the report depends on the batch size")
    print("    multi: %d mutants in 2 batches; pinned: %d mutants, identical in 3, 10 and 1 batch(es)" % (
        s["mutants"], len(reports["pinned_schema"]["mutants"])))


def check_confirm_modes():
    full, alone, survivors = (load(n) for n in ("elig_schema", "elig_schema_alone", "elig_schema_survivors"))
    outside = sum(1 for m in alone["mutants"] if m["status"] != "eligible")
    need(not any("confirm" in m for m in alone["mutants"]) and alone["summary"]["unclassified"] == outside > 0,
         "elig (confirm = none): expected no v1-path run and the %d mutants outside the schema left without a class"
         % outside)
    # "crashes" and "survivors" differ only for mutants whose schema runs crashed or were stopped at a limit without
    # a failed check: elig has none, so the two reports hold the same mutants; hang has two (the hanging ones).
    need(full["mutants"] == survivors["mutants"] and full["summary"]["confirmed"] == survivors["summary"]["confirmed"],
         "elig: confirm = crashes and confirm = survivors differ without a crash-only mutant")
    final, crashes, kept = load("hang_schema"), load("hang_schema_crashes"), load("hang_schema_survivors")
    need(crashes["summary"]["confirmed"].get("crash-only") == 2 and "crash-only" not in kept["summary"]["confirmed"]
         and not ({"crash-only", "limit"} & set(final["summary"]["confirmed"])),
         "hang: the two hanging mutants are confirmed by \"crashes\" and by nothing else: %r / %r / %r"
         % (crashes["summary"]["confirmed"], kept["summary"]["confirmed"], final["summary"]["confirmed"]))
    need(all(one(kept, id=m["id"]).get("class") == m["class"] for m in crashes["mutants"]), "hang: a class depends on the confirm mode")
    need(all(one(final, id=m["id"]).get("class") == ("killed-limit" if m.get("class") == "killed-crash" else m.get("class"))
             for m in crashes["mutants"]), "hang: limit-final changed more than killed-crash into killed-limit")
    print("    confirm modes: none leaves the elig mutants outside the schema unclassified; crashes sends the 2 "
          "hanging mutants of hang through the v1 path, survivors and limit-final do not; the classes are the same "
          "(limit-final calls the two killed-limit)")


LAZY = {(s, c): "lazy_schema" if (s, c) == ("unsettled", "limit-final") else "lazy_schema_%s_%s" % (s, c.replace("-", "_"))
        for s in ("unsettled", "all") for c in ("limit-final", "crashes", "survivors", "none")}


def by_id(report):
    return {m["id"]: m for m in report["mutants"]}


def check_lazy_fixtures():
    """The three fixtures of lazy.c under the defaults (standalone = "unsettled", confirm = "limit-final")."""
    r, v1 = load("lazy_schema"), load("lazy_v1")
    decided = {mid: verdict for (_, mid), verdict in compare.v1_decisions(v1).items()}
    old = by_id(v1)
    # 1. Two mutants break the schema compile; the diagnostics find both in one round; the others run.
    bad = [m for m in r["mutants"] if m["status"] == "schema-unviable"]
    need(sorted((m["function"], m["operator"], m["replacement"]) for m in bad)
         == [("lazy_any", "logical", "&&"), ("lazy_mask", "arithmetic", "&")]
         and all(m["standalone"]["status"] == "unviable" and m["standalone"]["v1"] == "unviable"
                 and "within" in m["standalone"]["detail"] and decided[m["id"]] == "unviable" for m in bad),
         "lazy: the two mutants that do not compile are not both found and unviable: %r" % bad)
    table = r["sources"][0]["table"]
    need((table["search"], table["compiles"], table["rounds"]) == ("diagnostics", 2, [2]),
         "lazy: expected the two offenders from the diagnostics of one failed compile: %r" % table)
    rest = [m for m in r["mutants"] if m not in bad]
    need(all(m["status"] == "eligible" and any(compare.made(run) for run in m["runs"].values()) for m in rest),
         "lazy: a mutant other than the two offenders did not run in the schema")
    print("    lazy: the 2 mutants that do not compile found from the diagnostics of 1 failed schema compile "
          "(2 compiles), unviable with the compiler's message; the other %d ran" % len(rest))
    # 2. The standalone -O2 object passes, the schema run is stopped at the CPU limit.
    spin = one(r, function="lazy_sum", operator="increment")
    base = [src["baseline"]["hash"] for src in v1["sources"]]
    standalone = old[spin["id"]]
    need(decided[spin["id"]] == "live" and standalone["compile"]["hash"] not in base and "o0" not in standalone["compile"]
         and [kind(run) for run in standalone["runs"].values()] == ["pass"],
         "lazy: v1 does not run the -O2 object of the counting mutant to a pass: %r" % standalone)
    need([kind(run) for run in spin["runs"].values()] == ["limit"] and spin["class"] == "killed-limit"
         and "confirm" not in spin and "standalone" not in spin,
         "lazy: the counting mutant is not stopped at a limit and classed killed-limit by the engine: %r" % spin)
    times = load("lazy_schema.timing")
    need((times["timeouts_cpu"], times["timeouts_wall"]) == (1, 0), "lazy: not one stop at the CPU limit: %r" % times)
    print("    lazy: %s (`i++` made `i--` in lazy_sum): v1 survived, its -O2 object passes at once; the schema run was "
          "stopped at the CPU limit and the class is killed-limit. This is the accepted difference: a limit stop "
          "is final (%s)." % (spin["id"], DECISION))
    # 3. A duplicate pair, both killed.
    pair = [m for m in r["mutants"] if m["function"] == "lazy_twice" and m["operator"] == "statement-deletion"]
    need(len(pair) == 2 and sorted(decided[m["id"]] for m in pair) == ["duplicate", "live"]
         and all(m["class"] == "killed-assert" and "standalone" not in m for m in pair),
         "lazy: the duplicate pair is not killed in both with standalone = \"unsettled\": %r" % pair)
    dup = [m for m in pair if decided[m["id"]] == "duplicate"][0]
    every = by_id(load(LAZY[("all", "limit-final")]))
    need("class" not in every[dup["id"]] and every[dup["id"]]["standalone"]["v1"] == "duplicate"
         and every[[m for m in pair if m is not dup][0]["id"]]["class"] == "killed-assert",
         "lazy: with standalone = \"all\" the duplicate is not v1's duplicate: %r" % every[dup["id"]])
    print("    lazy: duplicate pair %s / %s: both killed-assert with standalone = \"unsettled\" (no standalone compile), "
          "killed-assert and duplicate with \"all\"" % (pair[0]["id"], pair[1]["id"]))


def check_lazy_modes():
    """Both values of `standalone` and the four of `confirm` on lazy: what each changes, and nothing else."""
    reports = {key: by_id(load(name)) for key, name in LAZY.items()}
    for key, name in LAZY.items():
        sound(name)
    for c in ("limit-final", "crashes", "survivors", "none"):
        lazy, full = reports[("unsettled", c)], reports[("all", c)]
        for mid, m in full.items():
            mine = lazy[mid]
            if "class" in m:
                need(mine.get("class") == m["class"], "lazy (%s): %s is %s with all, %s with unsettled" % (
                    c, mid, m["class"], mine.get("class")))
            elif "class" in mine:  # v1 does not run it; the schema settled it, or v1's decision among the unsettled
                need(m["standalone"]["v1"] in compare.NOT_RUN and (
                    "standalone" not in mine or mine["standalone"]["v1"] == "live"), "lazy (%s): %s" % (c, mid))
            else:
                need(mine.get("standalone", {}).get("v1") == m.get("standalone", {}).get("v1") or c == "none",
                     "lazy (%s): %s has another v1 verdict" % (c, mid))
    for s in ("unsettled", "all"):
        final, crashes, survivors, none = (reports[(s, c)] for c in ("limit-final", "crashes", "survivors", "none"))
        for mid, m in crashes.items():
            if final[mid].get("class") == "killed-limit":  # a limit stop is final: no v1-path run
                need("confirm" in m and "confirm" not in final[mid], "lazy (%s): %s" % (s, mid))
            else:
                need(final[mid].get("class") == m.get("class"), "lazy (%s): limit-final moved %s" % (s, mid))
            if "confirm" not in m or m.get("schema_class") in ("survived", "unreached"):
                need(survivors[mid].get("class") == m.get("class"), "lazy (%s): survivors moved %s" % (s, mid))
            need("confirm" not in none[mid], "lazy (%s): confirm = none ran the v1 path" % s)
    lines = []
    for key, name in LAZY.items():
        summary = load(name)["summary"]
        lines.append("      %-9s %-11s classes %s, v1 not run %s, standalone compiles %d, killed without one %d" % (
            key + (summary["classes"], summary["v1_not_run"], summary["standalone_compiled"],
                   summary["killed_without_standalone"])))
    print("    lazy, both values of standalone and the four of confirm (classes compared mutant by mutant):")
    print("\n".join(lines))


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
    check_lazy_fixtures()
    check_lazy_modes()


if __name__ == "__main__":
    main()
