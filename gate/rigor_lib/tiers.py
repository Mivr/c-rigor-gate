"""The tiers of a grade (P003 section 9, T137): `merge` and `nightly`; a leaf module, so the verdict reads the names
without the grade driver (#371). grade_tier says which tier a grading has; the verdict gets that tier as data."""

MERGE = "merge"
NIGHTLY = "nightly"
TIERS = (MERGE, NIGHTLY)
DEFAULT = NIGHTLY
