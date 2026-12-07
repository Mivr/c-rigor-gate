"""`c_fuzz` runs: the budgets, the argument checks and the macro `fuzz_run` in front of the rule (rules/fuzz_rule.bzl, the
action and its outputs). See docs/fuzz.md.
"""

load("@gate//rules:fuzz_rule.bzl", _fuzz_run_rule = "fuzz_run")

# The budget of a target, in runs, by the grade's tier (`-c rigor.fuzz_tier=merge|nightly`; merge when unset): a merge grade
# runs `FUZZ_MERGE_RUNS`, a nightly grade `FUZZ_NIGHTLY_RUNS`. The budget is runs, never time: a run that stops before its
# budget is `fuzz-budget-short` (an error). `runs` on the target lowers the budget of both tiers for a slow target, never below
# `FUZZ_FLOOR_RUNS` nor above the sealed maximum, and only as a literal (the `buckfiles` judge); the judge shows a lowered budget
# (`fuzz-budget-declared`, info). The floor and the maximum are those of `native/src/fuzz.h` (selftest/files.sh compares them).
FUZZ_MERGE_RUNS = 200000
FUZZ_NIGHTLY_RUNS = 2000000
FUZZ_MAX_RUNS = 2000000
FUZZ_FLOOR_RUNS = 10000

# A hang guard, not a budget: the longest a budget run fuzzes, in seconds, by the tier (libFuzzer's `-max_total_time`). A run
# that reaches it is short of its budget. With `FUZZ_START_SECONDS` for the replay and the start, it stays within the quiet limit
# of a Buck2 command in a grade, 900 s at merge and 3,600 s at nightly (docs/grade.md, `native/grade/tree_limits.c`; selftest/files.sh
# checks the sums): one action that runs alone for longer stops the grade. `-c rigor.fuzz_seconds=N` lowers the guard, never raises
# it: the selftests use it.
FUZZ_MERGE_SECONDS = 600
FUZZ_NIGHTLY_SECONDS = 3300
FUZZ_START_SECONDS = 300

# Directories of seed inputs, found by name anywhere in the package of a `c_fuzz`: every file in one must be in `corpus`, or the
# run fails without fuzzing (the macro `fuzz_run` below). A loading error would end the grade in an internal error of a later gate.
_SEED_DIRS = ["**/*corpus*/**", "**/seed/**", "**/seeds/**"]

def _tier():
    """The grade's tier (`-c rigor.fuzz_tier`): merge when unset, so a grade that names no tier stays cheap."""
    tier = read_root_config("rigor", "fuzz_tier", "merge")
    if tier not in ("merge", "nightly"):
        fail("rigor.fuzz_tier must be merge or nightly, got {!r}".format(tier))
    return tier

def _tier_runs():
    """The most runs of the grade's tier."""
    return FUZZ_NIGHTLY_RUNS if _tier() == "nightly" else FUZZ_MERGE_RUNS

def fuzz_seconds():
    """The longest a budget run of the grade's tier fuzzes, lowered by `-c rigor.fuzz_seconds`; a bad value is a loading error."""
    most = FUZZ_NIGHTLY_SECONDS if _tier() == "nightly" else FUZZ_MERGE_SECONDS
    given = read_root_config("rigor", "fuzz_seconds", None)
    if given == None:
        return most
    if not given.isdigit() or int(given) < 1 or int(given) > most:
        fail("rigor.fuzz_seconds must be a whole number of seconds in [1, {}], got {!r}".format(most, given))
    return int(given)

def fuzz_runs(macro, runs):
    """The budget of a `c_fuzz`: its `runs` (or the nightly default), capped by the tier; a bad `runs` is a loading error."""
    if runs != None and (type(runs) != "int" or runs < FUZZ_FLOOR_RUNS or runs > FUZZ_MAX_RUNS):
        fail("{}: `runs` must be an integer in [{}, {}], got {!r}".format(macro, FUZZ_FLOOR_RUNS, FUZZ_MAX_RUNS, runs))
    return min(FUZZ_NIGHTLY_RUNS if runs == None else runs, _tier_runs())

def fuzz_corpus(macro, corpus):
    """The validated corpus: a list of plain relative file paths of the product (a `glob`), never a label."""
    if type(corpus) != "list":
        fail("{}: `corpus` must be a list of files, got {}".format(macro, type(corpus)))
    for item in corpus:
        if type(item) != "string" or not item or item.startswith(("/", "@", ":")) or ":" in item or ".." in item.split("/"):
            fail("{}: corpus entry {!r} must be a plain relative file path of this package".format(macro, item))
    return corpus

def fuzz_run(name, corpus = [], **kwargs):
    """The run of a `c_fuzz`, told the budget of its tier and which files of its package's seed directories `corpus` leaves out (docs/fuzz.md)."""
    _fuzz_run_rule(name = name, corpus = corpus, seconds = fuzz_seconds(), tier_runs = _tier_runs(), unnamed_seeds = [path for path in native.glob(_SEED_DIRS) if path not in corpus], **kwargs)
