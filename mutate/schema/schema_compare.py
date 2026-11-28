#!/usr/bin/env python3
"""Report and comparison of the schema mutation engine (T124, T142). Python 3 stdlib only.

    schema_compare.py collect --manifest M --out F
        Merge what the schema build made (the mutant lists, the tables, the reach runs, the kill actions of every
        batch and test group, the v1-path confirm runs) into one report {"engine": "schema", ...}: for every mutant
        of the lists its status (`eligible`, `ineligible` with a reason code, `schema-unviable`, `v1-not-run`), its
        schema runs per test, its confirm runs if it went through the v1 path, and its class. Fails if a mutant
        v1 would run is in no batch, or an eligible one has no entry for a test: nothing is dropped silently.
    schema_compare.py timing --manifest M --out F
        Sum the timing files of the kill actions (measurements only).
    schema_compare.py compare --v1 REPORT --schema REPORT [--out F] [--strict]
        For every mutant with a class in the schema report: the v1 class (killed-assert, killed-crash, survived)
        against it. Every disagreement is listed with id, file, line, operator and both sets of records. `unreached`
        means "no test executes the mutated site", which v1 can only see as a survivor, so the two compare as equal.
        A disagreement that is explained by construction (v1 ran the -O0 object of a mutant the optimiser had
        folded) says so. The class the schema runs alone gave (`schema_class`) is compared too and counted apart
        (`raw`): a raw disagreement that the confirm runs removed is not a disagreement of the engine. With --strict
        the exit status is 1 if any disagreement is unexplained.

The class of a mutant is decided from its run records by `classify`, the one definition both sides use; it is the rule
of `rigor mutants` (mutants_verdict.outcome_of_run / mutant_outcomes) without the baseline-id cross-check.
"""

import argparse
import json
import re
import sys

CHECK_FAILURE = re.compile(r"[0-9]+ of [0-9]+ checks failed; first: ")
SURVIVED, KILLED_ASSERT, KILLED_CRASH, UNREACHED, BAD = "survived", "killed-assert", "killed-crash", "unreached", "bad-results"
KILLED_LIMIT = "killed-limit"  # T143: stopped at a limit and classed by the engine (`confirm = "limit-final"`)
EQUAL_CLASSES = {(SURVIVED, UNREACHED), (UNREACHED, SURVIVED), (KILLED_CRASH, KILLED_LIMIT), (KILLED_LIMIT, KILLED_CRASH)}
SKIPS = ("killed_by", "left_to_v1", "limit_by")  # a run not made, and why (never a pass)
LIMIT_FINAL = "limit-final"


def made(run):
    """Was this run made (a record), not skipped or left out as unreached?"""
    return not run.get("unreached") and not any(key in run for key in SKIPS)


def read_json(path):
    with open(path, "rb") as handle:
        return json.loads(handle.read())


def write_json(path, obj):
    with open(path, "wb") as handle:
        handle.write((json.dumps(obj, sort_keys=True, separators=(",", ":")) + "\n").encode())


def outcome(record):
    """'assert' | 'crash' | 'pass' | 'bad' for one run record {"rc", "timed_out", "results"}."""
    if record["timed_out"] or record["rc"] not in (0, 1) or not record["results"]:
        return "crash"
    lines = []
    for raw in record["results"].split("\n"):
        if not raw:
            continue
        try:
            obj = json.loads(raw)
        except ValueError:
            return "bad"
        if isinstance(obj, dict) and "summary" in obj and "id" not in obj:
            continue  # the closing line of ctest's results
        if not isinstance(obj, dict) or "status" not in obj or obj["status"] == "skip":
            return "bad"
        lines.append(obj)
    failed = [obj for obj in lines if obj["status"] != "pass"]
    if not lines or (record["rc"] == 0 and failed) or (record["rc"] == 1 and not failed):
        return "bad"
    if any(isinstance(obj.get("reason"), str) and CHECK_FAILURE.match(obj["reason"]) for obj in failed):
        return "assert"
    return "crash" if failed else "pass"


def classify(runs, limits=False):
    """The class of a mutant from its runs {test: record}: a record is a run, {"killed_by": T} a run v1 skipped after
    a kill, {"unreached": True} a run the schema engine did not make because no execution reaches the mutant,
    {"left_to_v1": T} a run it did not make because test T ran into a limit and the v1 path makes all the runs,
    {"limit_by": T} a run it did not make because test T ran into a limit, which is final (T143). With LIMITS (the
    engine's runs under `confirm = "limit-final"`) a run stopped at a limit makes the class `killed-limit` unless a
    run failed a check; otherwise it is a crash, as v1 counts a timeout."""
    kinds = []
    for record in runs.values():
        if "killed_by" in record:
            kinds.append("assert")
        elif "limit_by" in record:
            kinds.append("limit")
        elif made(record):
            kind = outcome(record)
            kinds.append("limit" if limits and kind == "crash" and record["timed_out"] else kind)
    if "bad" in kinds:
        return BAD
    if "assert" in kinds:
        return KILLED_ASSERT
    if "limit" in kinds:
        return KILLED_LIMIT
    if "crash" in kinds:
        return KILLED_CRASH
    return SURVIVED if kinds else UNREACHED


def saved_runs(tests, runs):
    """Runs of this mutant after the first test that killed it by a failed check (v1's stop at the first kill, T121)
    that were made all the same (zero under `stop_on = assert`)."""
    done = [t for t in tests if made(runs[t])]
    for position, test in enumerate(done):
        if outcome(runs[test]) == "assert":
            return len(done) - position - 1
    return 0


def load_kills(manifest):
    """({id: {test: run}}, [(batch number, test, baseline record)]) of the kill actions. A mutant in two batches, a
    test in two groups of one batch, or a batch file that names a mutant it was not given is an error."""
    runs, baselines = {}, []
    for number, batch in enumerate(manifest["kills"]):
        mine = {}
        for path in batch["groups"]:
            group = read_json(path)
            for mid, found in group["runs"].items():
                if mid not in batch["mutants"] or set(found) & set(mine.get(mid, {})):
                    sys.exit("schema_compare.py: %s holds runs that are not its own (mutant %s)" % (path, mid))
                mine.setdefault(mid, {}).update(found)
            baselines.extend((number, test, record) for test, record in group["baseline"].items())
        if set(mine) & set(runs):
            sys.exit("schema_compare.py: a mutant is in two batches")
        runs.update(mine)
    return runs, baselines


def load_confirm(manifest):
    """{id: {test: record}} of the v1-path runs (one file per test group, in the order of the groups)."""
    confirm = {}
    for mid, paths in manifest.get("confirm", {}).items():
        confirm[mid] = {}
        for path in paths:
            confirm[mid].update(read_json(path)["runs"])
    return confirm


def baseline_check(manifest):
    """{test: True when the reach run reproduced the unmutated run of the v1 path}."""
    same = {}
    for test, path in manifest["reach"].items():
        same[test] = read_json(path)["record"] == read_json(manifest["baseline_runs"][test])
    return same


def batched(manifest):
    """The ids the kill actions were given; an id given twice is an error."""
    seen = set()
    for batch in manifest["kills"]:
        if seen & set(batch["mutants"]) or len(set(batch["mutants"])) != len(batch["mutants"]):
            sys.exit("schema_compare.py: a mutant was given to two kill batches")
        seen |= set(batch["mutants"])
    return seen


def check_limit_by(mid, runs):
    """A `limit_by` entry is never a pass: the test it names must hold a run of this mutant stopped at a limit."""
    for run in runs.values():
        if "limit_by" in run:
            first = runs.get(run["limit_by"], {})
            if not made(first) or not first.get("timed_out"):
                sys.exit("schema_compare.py: mutant %s has a run left out after a limit that %s did not reach"
                         % (mid, run["limit_by"]))


def mutant_entry(m, tests, table, live, runs, confirm, limits=False):
    """The report entry of one mutant of a list. LIMITS: a run stopped at a limit is final (`limit-final`)."""
    by_id = {e["id"]: e for e in table["entries"]}
    item = {k: m[k] for k in ("id", "file", "function", "line", "operator", "original", "replacement")}
    mid = m["id"]
    if mid in by_id:
        mine = runs.get(mid)
        if mine is None or set(mine) != set(tests):
            sys.exit("schema_compare.py: mutant %s is in a schema but has no run entry for every test" % mid)
        check_limit_by(mid, mine)
        item.update(status="eligible", index=by_id[mid]["index"], runs=mine, schema_class=classify(mine, limits),
                    saved=saved_runs(tests, mine))
        item["class"] = item["schema_class"]
    elif mid in table["ineligible"]:
        item.update(status="ineligible", reason=table["ineligible"][mid])
    elif mid in table["unviable"]:
        item.update(status="schema-unviable", reason="schema-unviable")
    else:
        item.update(status="v1-not-run" if mid not in live else "missing")
    if mid not in confirm and any("left_to_v1" in run for run in item.get("runs", {}).values()):
        sys.exit("schema_compare.py: mutant %s was left to the v1 path, which has no run of it" % mid)
    if mid in confirm and any("limit_by" in run for run in item.get("runs", {}).values()):
        sys.exit("schema_compare.py: mutant %s was stopped at a limit, which is final, and went through the v1 path" % mid)
    if mid in confirm:
        if set(confirm[mid]) != set(tests):
            sys.exit("schema_compare.py: the v1 path has no run entry of mutant %s for every test" % mid)
        item["confirm"] = confirm[mid]
        item["class"] = classify(confirm[mid])
    return item


EMPTY_TABLE = {"entries": [], "ineligible": {}, "unviable": [], "reasons": {}, "compiles": 0, "live": 0, "eligible": 0}


def source_entry(spec, tests, runs, confirm, given, limits=False):
    listing = read_json(spec["gen"])
    table = read_json(spec["table"]) if spec.get("table") else EMPTY_TABLE
    live = set(spec["live"])
    if live - given:
        sys.exit("schema_compare.py: %d mutant(s) of %s that v1 would run are in no kill batch" % (len(live - given), spec["rel"]))
    mutants = [mutant_entry(m, tests, table, live, runs, confirm, limits) for m in listing["mutants"]]
    return {"file": listing["file"], "sha256": listing["sha256"], "table": {k: table[k] for k in (
        "live", "eligible", "reasons", "compiles")}}, mutants


def count_by(items):
    count = {}
    for item in items:
        count[item] = count.get(item, 0) + 1
    return dict(sorted(count.items()))


def run_counts(mutants):
    """How the (eligible mutant, test) pairs were spent, and how many v1-path runs the confirm step made."""
    done = unreached = skipped = saved = confirm_runs = left = limited = 0
    for m in mutants:
        for run in m.get("runs", {}).values():
            done += 1 if made(run) else 0
            unreached += 1 if run.get("unreached") else 0
            skipped += 1 if "killed_by" in run else 0
            left += 1 if "left_to_v1" in run else 0
            limited += 1 if "limit_by" in run else 0
        saved += m.get("saved", 0)
        confirm_runs += sum(1 for run in m.get("confirm", {}).values() if "killed_by" not in run)
    return {"kill_runs": done, "unreached_pairs": unreached, "skipped_after_kill": skipped, "left_to_v1_pairs": left,
            "skipped_after_limit": limited, "kill_runs_after_first_kill": saved, "confirm_runs": confirm_runs}


def reach_mismatches(mutants, reach):
    """[(id, test)] where a kill action's own baseline disagrees with the test's reach action on whether the test
    executes the mutant's site (a test whose control flow differs from run to run)."""
    found = []
    for m in mutants:
        for test, run in m.get("runs", {}).items():
            if not any(key in run for key in SKIPS) and bool(run.get("unreached")) == (m["index"] in reach[test]):
                found.append([m["id"], test])
    return found


def confirm_reasons(mutants):
    """Why each confirmed mutant went through the v1 path."""
    why = []
    for m in mutants:
        if "confirm" in m:
            why.append("not-in-schema" if m["status"] != "eligible" else
                       {KILLED_CRASH: "crash-only", SURVIVED: "survived", UNREACHED: "unreached",
                        BAD: "bad-results", KILLED_LIMIT: "limit"}.get(m["schema_class"], "other"))
    return count_by(why)


def summary(manifest, sources, mutants, checks, baselines):
    tests = manifest["tests"]
    reach = {t: set(read_json(p)["reached"]) for t, p in manifest["reach"].items()}
    expected = {t: read_json(p) for t, p in manifest["baseline_runs"].items()}
    eligible = sum(1 for m in mutants if m["status"] == "eligible")
    out = {"mutants": len(mutants), "status": count_by(m["status"] for m in mutants),
           "not_eligible": count_by(m["reason"] for m in mutants if m["status"] in ("ineligible", "schema-unviable")),
           "classes": count_by(m["class"] for m in mutants if "class" in m),
           "killed_limit": sorted(m["id"] for m in mutants if m.get("class") == KILLED_LIMIT),
           "schema_classes": count_by(m["schema_class"] for m in mutants if "schema_class" in m),
           "unclassified": sum(1 for m in mutants if "class" not in m and m["status"] != "v1-not-run"),
           "v1_runs_without_stop": eligible * len(tests), "baseline_reproduced": checks,
           "action_baselines": len(baselines),
           "action_baselines_differ": sorted([number, test] for number, test, record in baselines if record != expected[test]),
           "reach_mismatches": reach_mismatches(mutants, reach),
           "batch": manifest.get("batch"), "batches": len(manifest["kills"]), "test_groups": manifest.get("test_groups"),
           "kill_actions": sum(len(batch["groups"]) for batch in manifest["kills"]),
           "confirm_mode": manifest.get("confirm_mode"), "stop_on": manifest.get("stop_on"),
           "confirmed": confirm_reasons(mutants),
           "schema_compiles": sum(s["table"]["compiles"] for s in sources)}
    out.update(run_counts(mutants))
    return out


def cmd_collect(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    manifest = read_json(args.manifest)
    tests = manifest["tests"]
    runs, baselines = load_kills(manifest)
    confirm, given = load_confirm(manifest), batched(manifest)
    limits = manifest.get("confirm_mode") == LIMIT_FINAL
    sources, mutants = [], []
    for spec in manifest["sources"]:
        source, found = source_entry(spec, tests, runs, confirm, given, limits)
        sources.append(source)
        mutants.extend(found)
    write_json(args.out, {"schema": 2, "engine": "schema", "label": manifest["label"], "tests": tests,
                          "sources": sources, "mutants": mutants,
                          "summary": summary(manifest, sources, mutants, baseline_check(manifest), baselines)})


def cmd_timing(argv):
    """One file from the timing files of the kill actions: per test binary start, the baseline and every mutant run."""
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    total = {"actions": 0, "binary_starts": 0, "binary_wall_ms": 0, "baseline_runs": 0, "baseline_wall_ms": 0,
             "baseline_cpu_ms": 0, "mutant_runs": 0, "mutant_wall_ms": 0, "mutant_cpu_ms": 0, "timeouts_cpu": 0,
             "timeouts_wall": 0, "timeout_wall_ms": 0, "timeout_cpu_ms": 0}
    for path in read_json(args.manifest):
        total["actions"] += 1
        for times in read_json(path).values():
            total["binary_starts"] += 1
            total["binary_wall_ms"] += times["binary_wall_ms"]
            for name, run in times["runs"].items():
                kind = "baseline" if name == "baseline" else "mutant"
                total[kind + "_runs"] += 1
                total[kind + "_wall_ms"] += run["wall_ms"]
                total[kind + "_cpu_ms"] += run["cpu_ms"]
                if run["timed_out"]:
                    total["timeouts_cpu" if run["timed_out"] == 1 else "timeouts_wall"] += 1
                    total["timeout_wall_ms"] += run["wall_ms"]
                    total["timeout_cpu_ms"] += run["cpu_ms"]
    write_json(args.out, total)


def folded_live(report):
    """{(file, id)} of the mutants v1 ran through their -O0 object: their -O2 object equalled the baseline's or an
    earlier mutant's, and the -O0 object told them apart."""
    base = {s["file"]: s["baseline"]["hash"] for s in report["sources"]}
    seen, found = set(), set()
    for m in report["mutants"]:
        comp = m["compile"]
        if comp["status"] != "ok":
            continue
        key = (m["file"], comp["hash"])
        if (comp["hash"] == base[m["file"]] or key in seen) and "o0" in comp:
            found.add((m["file"], m["id"]))
        seen.add(key)
    return found


def disagreement(m, old, v1_class, folded):
    why = "v1 ran the -O0 object of a mutant the optimiser folded at -O2" if (m["file"], m["id"]) in folded else None
    return {"file": m["file"], "line": m["line"], "operator": m["operator"], "id": m["id"],
            "function": m["function"], "original": m["original"], "replacement": m["replacement"],
            "v1": v1_class, "schema": m["class"], "schema_runs_class": m.get("schema_class"),
            "confirmed": "confirm" in m, "explained": why is not None, "why": why,
            "v1_runs": old["runs"], "schema_runs": m.get("runs"), "confirm_runs": m.get("confirm")}


def same_class(one, other):
    return one == other or (one, other) in EQUAL_CLASSES


def compare(v1, schema):
    """{"agree": n, "disagreements": [...], "unexplained": n, "raw": {...}} of two reports of one module. Compared:
    every mutant with a class in the schema report. "raw" counts the same comparison for the class the schema runs
    alone gave (before any confirm run), with the ids that disagree."""
    by_key = {(m["file"], m["id"]): m for m in v1["mutants"]}
    folded = folded_live(v1)
    agree, found, raw_agree, raw_found = 0, [], 0, []
    for m in schema["mutants"]:
        if "class" not in m:
            continue
        old = by_key.get((m["file"], m["id"]))
        if old is None or not old.get("runs"):
            found.append({"file": m["file"], "line": m["line"], "operator": m["operator"], "id": m["id"],
                          "v1": None, "schema": m["class"], "explained": None, "why": "v1 has no run of it"})
            continue
        v1_class = classify(old["runs"])
        if "schema_class" in m or m.get("status") == "eligible":
            raw = m.get("schema_class", m["class"])
            if same_class(v1_class, raw):
                raw_agree += 1
            else:
                raw_found.append({"id": m["id"], "file": m["file"], "line": m["line"], "operator": m["operator"],
                                  "v1": v1_class, "schema_runs_class": raw, "final": m["class"]})
        if same_class(v1_class, m["class"]):
            agree += 1
        else:
            found.append(disagreement(m, old, v1_class, folded))
    return {"compared": agree + len(found), "agree": agree, "disagreements": found,
            "unexplained": sum(1 for d in found if not d["explained"]),
            "raw": {"compared": raw_agree + len(raw_found), "agree": raw_agree, "disagreements": raw_found}}


def render(result, label):
    raw = result["raw"]
    lines = ["%s: %d mutants compared, %d agree, %d disagree (%d unexplained); schema runs alone: %d of %d agree"
             % (label, result["compared"], result["agree"], len(result["disagreements"]), result["unexplained"],
                raw["agree"], raw["compared"])]
    for d in result["disagreements"]:
        lines.append("  %s:%s %s %s: v1 %s, schema %s%s" % (d["file"], d["line"], d["operator"], d["id"], d["v1"], d["schema"],
                                                           " (explained: %s)" % d["why"] if d["explained"] else ""))
    for d in raw["disagreements"]:
        lines.append("  raw %s:%s %s %s: v1 %s, schema runs %s, final %s" % (d["file"], d["line"], d["operator"], d["id"],
                                                                         d["v1"], d["schema_runs_class"], d["final"]))
    return "\n".join(lines) + "\n"


def cmd_compare(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--v1", required=True)
    parser.add_argument("--schema", required=True)
    parser.add_argument("--out")
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args(argv)
    schema = read_json(args.schema)
    result = compare(read_json(args.v1), schema)
    result["label"] = schema["label"]
    sys.stdout.write(render(result, schema["label"]))
    if args.out:
        write_json(args.out, result)
    if args.strict and result["unexplained"]:
        sys.exit(1)


COMMANDS = {"collect": cmd_collect, "timing": cmd_timing, "compare": cmd_compare}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in COMMANDS:
        sys.exit("usage: schema_compare.py {%s} ..." % "|".join(COMMANDS))
    COMMANDS[sys.argv[1]](sys.argv[2:])
