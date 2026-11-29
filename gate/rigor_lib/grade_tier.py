"""Grade tiers (P003 section 9, T137): `merge` defers the mutation that can only report; `nightly` is the whole grade.

`rigor grade --tier merge|nightly` (default `nightly`, exactly the grade before tiers). The tier is bound into the
verdict's `core.inputs`, so a merge PASS and a nightly PASS differ. The one thing a tier changes today is which
modules the `mutants` and `mutants-witness` gates mutate (`split`); docs/grade.md has the table of what each tier runs.

A module is deferred at tier `merge` when no finding of its mutation can be an error: it is level L2 (a survivor is info
there) and the technique matrix (`profiles.required`) over its profiles does not make `mutation_zero_survivors` a `gate`
at that level. Its profiles are the row of the grade's applicability table (#34: computed from the facts, plus what the
policy declares); without a table (a caller that builds the grading by hand) only the declared ones. A profile can only
keep a module, never defer one the level keeps: a declared profile adds checks, it does not remove them. A deferred
module is not built and not run.
"""

from rigor_lib import applicability, grade_applicability, grade_policy, policy_check, profiles
from rigor_lib.findings import SEVERITY_INFO, finding

MERGE = "merge"
NIGHTLY = "nightly"
TIERS = (MERGE, NIGHTLY)
DEFAULT = NIGHTLY
TECHNIQUE = "mutation_zero_survivors"
RULE = "mutation-deferred"


def tier_of(g):
    """The tier of the grading; callers that build args by hand may omit it (nightly)."""
    return getattr(g.args, "tier", None) or DEFAULT


def deferral(level, declared):
    """The reason a module at LEVEL with the DECLARED profiles (a tuple, or None) is deferred at tier `merge`, or None
    when its mutation can raise an error and must run. An unknown level or profile is never deferred (the policy gate
    reports it; here the safe side is to mutate)."""
    if declared is None:
        return "level L2: a surviving mutant is an info finding" if level == "L2" else None
    try:
        mode = profiles.required(declared, level).get(TECHNIQUE)
    except ValueError:
        return None
    if mode == profiles.GATE:
        return None
    where = "reported" if mode == profiles.REPORT else "not applied"
    return "profile %s at %s: %s is %s" % ("+".join(declared), level, TECHNIQUE, where)


def declared_profiles(path):
    """{module label: tuple of declared profiles} of the policy file at PATH (modules without `profile` are absent)."""
    found = {}
    for label, table in grade_policy.module_tables(grade_policy.load_document(path)).items():
        names = policy_check.declared_profiles(label, table)
        if names is not None:
            found[label] = names
    return found


def module_profiles(g):
    """{module label: tuple of profiles}: the rows of the grading's applicability table, else the declared profiles."""
    path = grade_applicability.table_path(g)
    if path is None:
        return declared_profiles(grade_policy.policy_path(g))
    return applicability.profiles_of(applicability.load_table(path))


def merge_deferral(level, names):
    """The reason a module at LEVEL with the profiles NAMES (a tuple, or None) is deferred at tier `merge`, or None: only
    when the level alone defers it AND its profiles do not gate its mutation (`deferral` of both)."""
    by_level = deferral(level, None)
    if by_level is None or names is None:
        return by_level
    by_profile = deferral(level, names)
    return None if by_profile is None else "%s; %s" % (by_level, by_profile)


def split(g, modules):
    """(modules to mutate, [(module, reason)] deferred) for the grading G. Nothing is deferred at tier `nightly`."""
    if tier_of(g) != MERGE:
        return list(modules), []
    found = module_profiles(g)
    kept, deferred = [], []
    for module in modules:
        reason = merge_deferral(module.level, found.get(module.label))
        if reason is None:
            kept.append(module)
        else:
            deferred.append((module, reason))
    return kept, deferred


def findings(deferred):
    """One info `mutation-deferred` finding per deferred module."""
    return [finding(RULE, SEVERITY_INFO, module=m.label, level=m.level, reason=reason) for m, reason in deferred]


def metadata(g, deferred):
    """Gate metadata about the tier: empty at `nightly`, so that grade's results stay byte-for-byte what they were."""
    return {"tier": MERGE, "deferred": len(deferred)} if tier_of(g) == MERGE else {}
