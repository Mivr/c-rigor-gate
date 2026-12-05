"""`c_fuzz` runs: the budgets, the argument checks and the macro `fuzz_run` in front of the rule (rules/fuzz_rule.bzl, the
action and its outputs). See docs/fuzz.md.
"""

load("@gate//rules:fuzz_nightly.bzl", "nightly_attrs")
load("@gate//rules:fuzz_rule.bzl", _fuzz_run_rule = "fuzz_run")

# The budget of a target, in runs, by the grade's tier (`-c rigor.fuzz_tier=merge|nightly`; merge when unset): a merge grade
# runs at most `FUZZ_MERGE_RUNS`, a nightly grade `FUZZ_NIGHTLY_RUNS` by default. `runs` on the target lowers both, never
# above the sealed maximum. A slow target may declare fewer `runs`, down to what the policy demands: `FUZZ_POLICY_RUNS` when
# the policy sets no `fuzz_runs` (`FUZZ_DEFAULT_RUNS` of `native/src/fuzz.h`, which holds the same maximum; selftest/files.sh
# compares them). Below that the judge says `fuzz-short`.
FUZZ_MERGE_RUNS = 200000
FUZZ_NIGHTLY_RUNS = 2000000
FUZZ_MAX_RUNS = 2000000
FUZZ_POLICY_RUNS = 200000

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

def fuzz_runs(macro, runs):
    """The budget of a `c_fuzz`: its `runs` (or the nightly default), capped by the tier; a bad `runs` is a loading error."""
    if runs != None and (type(runs) != "int" or runs < 1 or runs > FUZZ_MAX_RUNS):
        fail("{}: `runs` must be an integer in [1, {}], got {!r}".format(macro, FUZZ_MAX_RUNS, runs))
    return min(FUZZ_NIGHTLY_RUNS if runs == None else runs, _tier_runs())

def fuzz_corpus(macro, corpus):
    """The validated corpus: a list of plain relative file paths of the product (a `glob`), never a label."""
    if type(corpus) != "list":
        fail("{}: `corpus` must be a list of files, got {}".format(macro, type(corpus)))
    for item in corpus:
        if type(item) != "string" or not item or item.startswith(("/", "@", ":")) or ":" in item or ".." in item.split("/"):
            fail("{}: corpus entry {!r} must be a plain relative file path of this package".format(macro, item))
    return corpus

def fuzz_run(name, corpus = [], deps = [], **kwargs):
    """The run of a `c_fuzz`, told which files of its package's seed directories `corpus` leaves out (docs/fuzz.md), and at
    nightly the sources of the modules in `deps` (for the dictionary) and the kept corpus `<name>.kept/` (rules/fuzz_nightly.bzl)."""
    unnamed = [path for path in native.glob(_SEED_DIRS) if path not in corpus]
    _fuzz_run_rule(name = name, corpus = corpus, unnamed_seeds = unnamed, **(kwargs | nightly_attrs(name, deps, _tier() == "nightly")))
