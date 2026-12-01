"""Grade tiers (P003 section 9, T137): `merge` and `nightly`.

`rigor grade --tier merge|nightly` (default `nightly`, exactly the grade before tiers). The tier is bound into the
verdict's `core.inputs`, so a merge PASS and a nightly PASS differ; docs/grade.md has the table of what each tier runs.

The merge tier used to defer the mutation of a module whose mutation could only report (a module of a rigor level
whose survivors were info). There are no levels since #31: every finding of every mutated module is an error, so no
mutation can only report and both tiers mutate every module. Deferring by measured cost is #33.

The tier names are in the leaf module `tiers` (#371).
"""

from rigor_lib.tiers import DEFAULT, MERGE


def tier_of(g):
    """The tier of the grading; callers that build args by hand may omit it (nightly)."""
    return getattr(g.args, "tier", None) or DEFAULT


def metadata(g):
    """Gate metadata about the tier: empty at `nightly`, so that grade's results stay byte-for-byte what they were."""
    return {"tier": MERGE} if tier_of(g) == MERGE else {}
