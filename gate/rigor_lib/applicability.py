"""Where each check applies, decided from computed facts (#34). Pure but for `load_table`.

The applicability table has one row per graded module (a product-cell target of kind `c_library`, `c_binary` or
`c_sim`): the profiles its facts force (`profiles.floor_reasons`, the floor rules F-adapter, F-concurrent, F-parser,
F-ui and F-wiring), the profiles its policy table declares, their union, and the techniques of the P003 matrix that
union reaches. A declared profile can only add to the facts, never take away: the union always holds every profile
the facts force, and `pure` when no rule applies, whatever is declared. A declared profile that lacks one the facts
force is the error `profile-below-floor`, as in `rigor policy-check`.

`rigor grade` computes the table once, in the gate `applicability` (grade_applicability.py), writes it to
`<work>/applicability.json` and binds it into the verdict's core: the gate's findings hold every row (info `applies`)
and the sha256 of the file (info `applicability-table`), so `findings_sha256` changes with any row. The gates that
used to read the declared `profile` read the file instead: `fuzz` (a module whose techniques hold `fuzz` must be
fuzzed) and `sim` (a module whose profiles meet `[sim] profiles` must be in a `c_sim`'s link closure). There are no
rigor levels (#31): this table says where a technique applies, and it applies at its one strictness; no tier reads it. A module table that still carries the obsolete `level` key is the error
`level-key-obsolete` (`obsolete_level`). See docs/profiles.md.
"""

from rigor_lib import facts_data, grade_policy, jsonio, obsolete_level, policy_check, profiles
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, finding

GATE_ID = "applicability"
SCHEMA = "applicability/1"
KINDS = policy_check.PRODUCT_KINDS
TABLE_NAME = "applicability.json"
FUZZ = "fuzz"
# Cells of the matrix whose qualifier is itself a fact (P003 4.1 prints them next to the cell, profiles.QUALIFIERS):
# an adapter is fuzzed "if it parses", a safety module's "decoders" are. Both are the F-parser fact, so the cell counts
# only when `parser` is among the module's profiles.
CONDITIONAL = {("fuzz", "adapter"): "parser", ("fuzz", "safety"): "parser"}
_ROW_KEYS = {"declared", "facts", "kind", "profiles", "techniques"}


def graded(label, facts):
    """True for the modules the table has a row for: product-cell targets of a graded kind."""
    return label.startswith("//") and facts.kind in KINDS


def techniques(names):
    """Sorted techniques of the matrix that a module with the profiles NAMES is held to.

    A technique counts when one of the profiles has a cell for it (gated or reported), except the cells of
    CONDITIONAL, which count only with their fact profile. Unknown names are ignored here: the row's
    `profile-unknown` finding judges them."""
    known = [name for name in names if name in profiles.PROFILES]
    found = []
    for technique in profiles.TECHNIQUES:
        for name in known:
            cell = profiles.MATRIX[technique].get(name)
            needs = CONDITIONAL.get((technique, name))
            if cell is not None and (needs is None or needs in known):
                found.append(technique)
                break
    return sorted(found)


def row(facts, structure, declared, prefixes=(), third_labels=frozenset()):
    """The table row of one module. DECLARED is the tuple of declared profile names, or None."""
    reasons = profiles.floor_reasons(facts, structure, prefixes, third_labels)
    floor = set(reasons) or {"pure"}
    union = sorted(floor | set(declared or ()))
    return {
        "kind": facts.kind,
        "facts": [[profile, rule, detail] for profile in sorted(reasons) for rule, detail in reasons[profile]],
        "declared": sorted(declared or ()),
        "profiles": union,
        "techniques": techniques(union),
    }


def row_findings(label, entry):
    """`profile-unknown` and `profile-below-floor` (errors) for a row whose declaration contradicts the facts."""
    declared = entry["declared"]
    if not declared:
        return []
    unknown = [name for name in declared if name not in profiles.PROFILES]
    if unknown:
        return [finding("profile-unknown", module=label, profile=name) for name in unknown]
    found = []
    for profile, rule, detail in entry["facts"]:
        if profile not in declared:
            key = "function" if rule == profiles.RULE_PARSER else "symbol"
            found.append(finding("profile-below-floor", module=label, profile=profile, floor_rule=rule,
                                 **{key: detail}))
    return found


def build(document, facts_by_label, structures, third=None, sourced=None):
    """(table, findings) for the parsed policy DOCUMENT, the facts and the structure facts ({label: Structure}).

    Every graded module of the facts gets a row, listed in the policy or not. A graded module whose structure facts
    should exist and do not is the error `structure-missing`: F-parser could not be decided for it, so its row would say
    less than the facts do (the row is still written, without F-parser). SOURCED is the set of modules with product
    sources (the ones `structure` builds facts for); None means every module with compiled units. A module whose only
    units are generated by a gate rule (`c_catalog`, `c_embed`) has no product source and no structure facts: F-parser
    is not applied to the gate's generated code."""
    tables = grade_policy.module_tables(document)
    prefixes = tuple(third.prefixes) if third else ()
    third_labels = frozenset(third.trusted) if third else frozenset()
    rows, found = {}, obsolete_level.findings(obsolete_level.OBSOLETE_RULE, obsolete_level.carriers(tables))
    for label in sorted(facts_by_label):
        facts = facts_by_label[label]
        if not graded(label, facts):
            continue
        expected = bool(facts.units) if sourced is None else label in sourced
        if expected and label not in structures:
            found.append(finding("structure-missing", module=label))
        declared = policy_check.declared_profiles(label, tables.get(label, {}))
        rows[label] = row(facts, structures.get(label), declared, prefixes, third_labels)
        found.extend(row_findings(label, rows[label]))
    table = {"schema": SCHEMA, "modules": rows}
    return table, found


def table_bytes(table):
    return jsonio.canonical_dumps(table)


def info_findings(table):
    """The rows as info findings (`applies`, one per module) and the sha256 of the table file (`applicability-table`):
    the gate result carries both, so the verdict's core commits to every row."""
    found = [finding("applies", severity=SEVERITY_INFO, module=label, **entry)
             for label, entry in sorted(table["modules"].items())]
    found.append(finding("applicability-table", severity=SEVERITY_INFO, sha256=jsonio.sha256_hex(table_bytes(table)),
                         modules=len(table["modules"])))
    return found


def _fail(path, why):
    raise InternalError("applicability table %s: %s" % (path, why))


def _names(value):
    return isinstance(value, list) and all(isinstance(item, str) for item in value) and value == sorted(set(value))


def _check_row(path, label, entry):
    if not facts_data.LABEL.fullmatch(label) or not label.startswith("//"):
        _fail(path, "bad module label %r" % (label,))
    if not isinstance(entry, dict) or set(entry) != _ROW_KEYS:
        _fail(path, "row %s must have exactly the keys %s" % (label, sorted(_ROW_KEYS)))
    if entry["kind"] not in KINDS:
        _fail(path, "row %s has a bad kind" % label)
    for key in ("declared", "profiles", "techniques"):
        if not _names(entry[key]):
            _fail(path, "row %s: %s must be a sorted list of distinct names" % (label, key))
    facts = entry["facts"]
    if not isinstance(facts, list) or not all(
            isinstance(item, list) and len(item) == 3 and all(isinstance(x, str) for x in item) for item in facts):
        _fail(path, "row %s: facts must be a list of [profile, rule, detail]" % label)
    forced = {item[0] for item in facts} or {"pure"}
    if not forced <= set(entry["profiles"]) or not set(entry["declared"]) <= set(entry["profiles"]):
        _fail(path, "row %s: profiles must hold every forced and every declared profile" % label)
    if entry["techniques"] != techniques(entry["profiles"]):
        _fail(path, "row %s: techniques do not follow from the profiles" % label)


def load_table(path):
    """The table at PATH, strictly checked (exit 2 on any defect)."""
    try:
        document = jsonio.strict_loads(jsonio.read_bytes(path))
    except (ValueError, UnicodeDecodeError) as exc:
        raise InternalError("applicability table %s is not valid JSON: %s" % (path, exc)) from exc
    if not isinstance(document, dict) or set(document) != {"schema", "modules"} or document["schema"] != SCHEMA:
        _fail(path, "must be {\"schema\": \"%s\", \"modules\": {...}}" % SCHEMA)
    if not isinstance(document["modules"], dict):
        _fail(path, "modules must be an object")
    for label, entry in document["modules"].items():
        _check_row(path, label, entry)
    return document


def with_technique(table, technique):
    """Sorted labels of the rows that hold TECHNIQUE."""
    return sorted(label for label, entry in table["modules"].items() if technique in entry["techniques"])


def with_profiles(table, names):
    """Sorted labels of the rows whose profiles meet NAMES."""
    wanted = set(names)
    return sorted(label for label, entry in table["modules"].items() if wanted & set(entry["profiles"]))


def profiles_of(table):
    """{label: tuple of profiles} of every row."""
    return {label: tuple(entry["profiles"]) for label, entry in table["modules"].items()}
